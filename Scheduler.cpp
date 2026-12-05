
#include "Scheduler.h"

#include <algorithm>
#include <chrono>

Scheduler::Scheduler(const Config& config)
    : config(config),
    memoryManager(config.maxOverallMem, config.memPerFrame),
    maxConcurrentProcesses(static_cast<std::uint32_t>(std::min<std::uint64_t>(
        config.numCpu,
        std::max<std::uint64_t>(1, config.maxOverallMem / config.memPerFrame)))),
    running(false),
    cpuTicks(0),
    idleCpuTicks(0),
    activeCpuTicks(0),
    activeCores(0),
    coreBusy(config.numCpu) {
    for (auto& busy : coreBusy) {
        busy.store(false);
    }
}

Scheduler::~Scheduler() {
    stop();
}

void Scheduler::addProcess(const std::shared_ptr<Process>& process) {
    if (!process || !running) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(processesMutex);

        for (const auto& existing : processes) {
            if (existing && existing->getPid() == process->getPid()) {
                return;
            }
        }

        processes.push_back(process);
    }

    if (process->isFinished()) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(queueMutex);
        readyQueue.push(process);
    }

    queueCondition.notify_one();
}

void Scheduler::start() {
    bool expected = false;

    if (!running.compare_exchange_strong(expected, true)) {
        return;
    }

    clockThread = std::thread(&Scheduler::clockFunction, this);

    workers.reserve(config.numCpu);

    for (std::uint32_t core = 0; core < config.numCpu; ++core) {
        workers.emplace_back(&Scheduler::workerFunction, this, core);
    }
}

void Scheduler::stop() {
    if (!running.exchange(false)) {
        return;
    }

    queueCondition.notify_all();
    tickCondition.notify_all();

    if (clockThread.joinable()) {
        clockThread.join();
    }

    for (std::thread& worker : workers) {
        if (worker.joinable()) {
            worker.join();
        }
    }

    workers.clear();
}

bool Scheduler::isRunning() const {
    return running.load();
}

std::uint64_t Scheduler::getCpuTicks() const {
    return cpuTicks.load();
}

std::uint64_t Scheduler::getIdleCpuTicks() const {
    return idleCpuTicks.load();
}

std::uint64_t Scheduler::getActiveCpuTicks() const {
    return activeCpuTicks.load();
}

std::uint32_t Scheduler::getUsedCoreCount() const {
    return activeCores.load();
}

std::uint32_t Scheduler::getAvailableCoreCount() const {
    const std::uint32_t used = activeCores.load();

    return used >= config.numCpu ? 0 : config.numCpu - used;
}

double Scheduler::getCpuUtilization() const {
    if (config.numCpu == 0) {
        return 0.0;
    }

    return static_cast<double>(activeCores.load()) * 100.0
        / static_cast<double>(config.numCpu);
}

bool Scheduler::isCoreBusy(std::uint32_t core) const {
    return core < coreBusy.size() && coreBusy[core].load();
}

std::size_t Scheduler::getReadyQueueSize() const {
    std::lock_guard<std::mutex> lock(queueMutex);
    return readyQueue.size();
}

std::vector<std::shared_ptr<Process>> Scheduler::getProcesses() const {
    std::lock_guard<std::mutex> lock(processesMutex);
    return processes;
}

bool Scheduler::waitForCpuTicks(
    std::uint64_t targetTick,
    const std::atomic<bool>& cancel
) const {
    std::unique_lock<std::mutex> lock(tickMutex);

    tickCondition.wait(lock, [this, targetTick, &cancel]() {
        return cpuTicks.load() >= targetTick
            || !running.load()
            || !cancel.load();
        });

    return cpuTicks.load() >= targetTick
        && running.load()
        && cancel.load();
}

void Scheduler::notifyTickWaiters() {
    tickCondition.notify_all();
}

MemoryManager& Scheduler::getMemoryManager() {
    return memoryManager;
}

const MemoryManager& Scheduler::getMemoryManager() const {
    return memoryManager;
}

bool Scheduler::waitForCpuTick(
    std::uint64_t targetTick,
    std::uint64_t& observedTick
) {
    std::unique_lock<std::mutex> lock(tickMutex);

    tickCondition.wait(lock, [this, targetTick]() {
        return cpuTicks.load() >= targetTick || !running.load();
        });

    if (!running.load()) {
        return false;
    }

    observedTick = cpuTicks.load();
    return observedTick >= targetTick;
}

void Scheduler::clockFunction() {
    while (running.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

        if (!running.load()) {
            break;
        }

        cpuTicks.fetch_add(1);

        const std::uint32_t active =
            std::min(activeCores.load(), config.numCpu);

        activeCpuTicks.fetch_add(active);
        idleCpuTicks.fetch_add(config.numCpu - active);

        const std::vector<std::shared_ptr<Process>> processSnapshot =
            getProcesses();

        bool processBecameReady = false;

        for (const std::shared_ptr<Process>& process : processSnapshot) {
            if (!process) {
                continue;
            }

            const Process::SleepTickResult sleepResult = process->tickSleep();
            if (sleepResult == Process::SleepTickResult::BECAME_READY) {
                std::lock_guard<std::mutex> lock(queueMutex);
                readyQueue.push(process);
                processBecameReady = true;
            }
            else if (sleepResult == Process::SleepTickResult::FINISHED) {
                memoryManager.release(process->getPid());
            }
            else if (process->tryResumeFromSemaphore(&synchronizationManager)) {
                std::lock_guard<std::mutex> lock(queueMutex);
                readyQueue.push(process);
                processBecameReady = true;
            }
        }

        if (processBecameReady) {
            queueCondition.notify_all();
        }

        tickCondition.notify_all();
    }
}

void Scheduler::workerFunction(std::uint32_t core) {
    while (running.load()) {
        std::shared_ptr<Process> process;

        bool insufficientMemory = false;

        {
            std::unique_lock<std::mutex> lock(queueMutex);

            queueCondition.wait(lock, [this]() {
                return !running.load()
                    || (!readyQueue.empty()
                        && activeCores.load() < maxConcurrentProcesses);
                });

            if (!running.load()) {
                return;
            }

            process = readyQueue.front();
            readyQueue.pop();

            if (process
                && !process->allowsOversizedMemory()
                && process->getMemorySize() > config.maxOverallMem) {
                readyQueue.push(process);
                insufficientMemory = true;
            }
            else {
                activeCores.fetch_add(1);
            }
        }

        if (insufficientMemory) {
            std::uint64_t observed = 0;
            waitForCpuTick(cpuTicks.load() + 1, observed);
            queueCondition.notify_all();
            continue;
        }

        if (!process
            || process->isFinished()
            || process->getState() != Process::READY) {
            activeCores.fetch_sub(1);
            queueCondition.notify_all();
            continue;
        }

        if (!memoryManager.allocate(
            process->getPid(),
            process->getMemorySize())) {
            process->setState(Process::FINISHED);
            memoryManager.release(process->getPid());
            activeCores.fetch_sub(1);
            queueCondition.notify_all();
            continue;
        }

        process->setCpuCoreId(static_cast<int>(core));
        process->setState(Process::RUNNING);
        coreBusy[core].store(true);

        std::uint64_t quantumTicksUsed = 0;
        std::uint64_t delayRemaining = 0;
        std::uint64_t observedTick = cpuTicks.load();
        std::uint64_t nextExecutionTick = observedTick + 1;

        while (running.load()) {
            if (!waitForCpuTick(nextExecutionTick, observedTick)) {
                break;
            }

            nextExecutionTick = observedTick + 1;
            ++quantumTicksUsed;

            if (delayRemaining > 0) {
                --delayRemaining;
            }
            else {
                // Invalid addresses must be reported by Process itself.
                // Do not confuse an invalid address with an ordinary page fault.
                if (!process->isNextMemoryAccessValid()) {
                    process->executeNextInstruction(
                        &memoryManager, &synchronizationManager);
                    memoryManager.release(process->getPid());
                    break;
                }

                // Bring the instruction's page into a frame if it is not
                // already resident. A replacement may evict another page.
                const std::uint64_t page =
                    process->getNextMemoryPage(config.memPerFrame);

                if (!memoryManager.accessPage(process->getPid(), page)) {
                    process->setState(Process::FINISHED);
                    memoryManager.release(process->getPid());
                    break;
                }

                process->executeNextInstruction(
                    &memoryManager, &synchronizationManager);

                const Process::State state = process->getState();

                if (state == Process::FINISHED) {
                    memoryManager.release(process->getPid());
                    break;
                }

                if (state == Process::WAITING) {
                    break;
                }

                delayRemaining = config.delaysPerExec > 0
                    ? config.delaysPerExec - 1
                    : 0;
            }

            if (config.scheduler == "rr"
                && quantumTicksUsed >= config.quantumCycles) {
                break;
            }
        }

        process->setCpuCoreId(-1);
        activeCores.fetch_sub(1);
        coreBusy[core].store(false);
        queueCondition.notify_all();

        if (process->getState() == Process::RUNNING) {
            process->setState(Process::READY);
        }

        if (running.load()
            && process->getState() == Process::READY) {
                {
                    std::lock_guard<std::mutex> lock(queueMutex);
                    readyQueue.push(process);
                }

                queueCondition.notify_one();
        }
    }
}
