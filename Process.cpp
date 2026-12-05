
#include "Process.h"
#include "MemoryManager.h"
#include "SynchronizationManager.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace {
    std::atomic<std::uint64_t> nextProcessId{ 0 };

    std::string getCurrentDateTime() {
        const std::time_t currentTime = std::time(nullptr);
        std::tm localTime{};

#ifdef _WIN32
        localtime_s(&localTime, &currentTime);
#else
        localtime_r(&currentTime, &localTime);
#endif

        std::ostringstream formattedTime;
        formattedTime << std::put_time(
            &localTime,
            "%m/%d/%Y %I:%M:%S%p"
        );

        return formattedTime.str();
    }

    std::size_t getMaximumForDepth(
        const std::vector<Instruction>& instructions
    ) {
        std::size_t maximumDepth = 0;

        for (const Instruction& instruction : instructions) {
            if (instruction.type == Instruction::FOR) {
                maximumDepth = std::max(
                    maximumDepth,
                    static_cast<std::size_t>(1)
                    + getMaximumForDepth(instruction.body)
                );
            }
        }

        return maximumDepth;
    }

    std::string formatAddress(std::uint32_t address) {
        std::ostringstream output;
        output << "0x" << std::hex << std::uppercase << address;
        return output.str();
    }
}

Operand::Operand()
    : isVariable(false), value(0) {
}

Operand::Operand(std::int64_t value)
    : isVariable(false), value(value) {
}

Operand::Operand(const std::string& variableName)
    : isVariable(true), variableName(variableName), value(0) {
}

Instruction::Instruction()
    : type(PRINT),
    value(0),
    sleepTicks(0),
    semaphorePermits(0),
    repeatCount(0),
    memoryAddress(0) {
}

Instruction Instruction::makePrint(const std::string& message) {
    Instruction instruction;
    instruction.type = PRINT;
    instruction.text = message;
    return instruction;
}

Instruction Instruction::makePrintVariable(
    const std::string& prefix,
    const std::string& variable
) {
    Instruction instruction;
    instruction.type = PRINT;
    instruction.text = prefix;
    instruction.printVariable = variable;
    return instruction;
}

Instruction Instruction::makeDeclare(
    const std::string& variable,
    std::int64_t value
) {
    Instruction instruction;
    instruction.type = DECLARE;
    instruction.variable = variable;
    instruction.value = value;
    return instruction;
}

Instruction Instruction::makeAdd(
    const std::string& destination,
    const Operand& first,
    const Operand& second
) {
    Instruction instruction;
    instruction.type = ADD;
    instruction.variable = destination;
    instruction.operand1 = first;
    instruction.operand2 = second;
    return instruction;
}

Instruction Instruction::makeSubtract(
    const std::string& destination,
    const Operand& first,
    const Operand& second
) {
    Instruction instruction;
    instruction.type = SUBTRACT;
    instruction.variable = destination;
    instruction.operand1 = first;
    instruction.operand2 = second;
    return instruction;
}

Instruction Instruction::makeSleep(std::uint64_t ticks) {
    Instruction instruction;
    instruction.type = SLEEP;
    instruction.sleepTicks = ticks;
    return instruction;
}

Instruction Instruction::makeRead(
    const std::string& variable,
    std::uint32_t address
) {
    Instruction instruction;
    instruction.type = READ;
    instruction.variable = variable;
    instruction.memoryAddress = address;
    return instruction;
}

Instruction Instruction::makeWrite(
    std::uint32_t address,
    const Operand& value
) {
    Instruction instruction;
    instruction.type = WRITE;
    instruction.memoryAddress = address;
    instruction.operand1 = value;
    return instruction;
}

Instruction Instruction::makeSemaphore(
    Type type,
    const std::string& name,
    std::uint64_t permits
) {
    Instruction instruction;
    instruction.type = type;
    instruction.variable = name;
    instruction.semaphorePermits = permits;
    return instruction;
}

Instruction Instruction::makeFor(
    const std::vector<Instruction>& instructions,
    std::uint64_t repeats
) {
    if (getMaximumForDepth(instructions) >= 3) {
        throw std::invalid_argument(
            "FOR instructions may be nested at most three levels."
        );
    }

    Instruction instruction;
    instruction.type = FOR;
    instruction.body = instructions;
    instruction.repeatCount = repeats;
    return instruction;
}

Process::Process(
    const std::string& name,
    const std::vector<Instruction>& instructions,
    std::uint64_t memorySize,
    bool allowOversizedMemory
)
    : name(name),
    createdAt(getCurrentDateTime()),
    pid(nextProcessId.fetch_add(1)),
    memorySize(memorySize),
    allowOversizedMemory_(allowOversizedMemory),
    memoryAccessViolation(false),
    invalidAddress(0),
    state(READY),
    cpuCoreId(-1),
    instructionIndex(0),
    instructionCount(0),
    remainingSleepTicks(0),
    blockedSemaphorePermits(0),
    semaphorePermitAcquired(false) {
    this->instructions = instructions;
    instructionCount = countExecutableInstructions(this->instructions);

    if (!this->instructions.empty()) {
        executionStack.push_back({
            &this->instructions,
            0,
            1
            });
    }

    if (instructionCount == 0) {
        state = FINISHED;
    }
}

const Instruction* Process::nextExecutableInstruction() {
    while (!executionStack.empty()) {
        ExecutionFrame& frame = executionStack.back();

        if (frame.nextIndex >= frame.body->size()) {
            if (frame.repeatsRemaining > 1) {
                --frame.repeatsRemaining;
                frame.nextIndex = 0;
            }
            else {
                executionStack.pop_back();
            }

            continue;
        }

        const Instruction& instruction =
            (*frame.body)[frame.nextIndex++];

        if (instruction.type != Instruction::FOR) {
            return &instruction;
        }

        if (instruction.repeatCount > 0 && !instruction.body.empty()) {
            executionStack.push_back({
                &instruction.body,
                0,
                instruction.repeatCount
                });
        }
    }

    return nullptr;
}

const Instruction* Process::peekNextExecutableInstruction() const {
    std::vector<ExecutionFrame> stack = executionStack;

    while (!stack.empty()) {
        ExecutionFrame& frame = stack.back();

        if (frame.nextIndex >= frame.body->size()) {
            if (frame.repeatsRemaining > 1) {
                --frame.repeatsRemaining;
                frame.nextIndex = 0;
            }
            else {
                stack.pop_back();
            }

            continue;
        }

        const Instruction& instruction =
            (*frame.body)[frame.nextIndex++];

        if (instruction.type != Instruction::FOR) {
            return &instruction;
        }

        if (instruction.repeatCount > 0 && !instruction.body.empty()) {
            stack.push_back({
                &instruction.body,
                0,
                instruction.repeatCount
                });
        }
    }

    return nullptr;
}

std::size_t Process::countExecutableInstructions(
    const std::vector<Instruction>& source
) {
    std::size_t count = 0;
    const std::size_t maximum =
        std::numeric_limits<std::size_t>::max();

    for (const Instruction& instruction : source) {
        std::size_t amount = 1;

        if (instruction.type == Instruction::FOR) {
            amount = 0;

            if (instruction.repeatCount > 0) {
                const std::size_t bodyCount =
                    countExecutableInstructions(instruction.body);

                if (bodyCount != 0
                    && instruction.repeatCount > maximum / bodyCount) {
                    amount = maximum;
                }
                else {
                    amount = bodyCount
                        * static_cast<std::size_t>(
                            instruction.repeatCount
                            );
                }
            }
        }

        if (amount > maximum - count) {
            return maximum;
        }

        count += amount;
    }

    return count;
}

const std::string& Process::getName() const {
    return name;
}

const std::string& Process::getCreatedAt() const {
    return createdAt;
}

std::uint64_t Process::getPid() const {
    return pid;
}

std::uint64_t Process::getMemorySize() const {
    return memorySize;
}

bool Process::allowsOversizedMemory() const {
    return allowOversizedMemory_;
}

std::uint64_t Process::getNextMemoryPage(
    std::uint64_t frameSize
) const {
    std::lock_guard<std::mutex> lock(processMutex);

    if (frameSize == 0) {
        return 0;
    }

    const Instruction* next = peekNextExecutableInstruction();
    if (next == nullptr) {
        return 0;
    }

    if (next->type == Instruction::READ ||
        next->type == Instruction::WRITE) {
        return static_cast<std::uint64_t>(next->memoryAddress) / frameSize;
    }

    if (next->type == Instruction::DECLARE
        || next->type == Instruction::ADD
        || next->type == Instruction::SUBTRACT
        || (next->type == Instruction::PRINT && !next->printVariable.empty())) {
        return 0;
    }

    const std::uint64_t pageCount =
        (memorySize + frameSize - 1) / frameSize;
    if (pageCount == 0) {
        return 0;
    }

    // Model instruction fetches in small blocks so a process builds a working
    // set across its virtual code pages without faulting on every instruction.
    constexpr std::size_t instructionsPerCodeBlock = 4;
    return (instructionIndex / instructionsPerCodeBlock) % pageCount;
}

bool Process::isNextMemoryAccessValid() const {
    std::lock_guard<std::mutex> lock(processMutex);

    const Instruction* next = peekNextExecutableInstruction();
    if (next == nullptr) {
        return true;
    }

    if (next->type != Instruction::READ &&
        next->type != Instruction::WRITE) {
        return true;
    }

    const std::uint64_t address = next->memoryAddress;

    return address < memorySize && memorySize - address >= 2;
}

bool Process::hasMemoryAccessViolation() const {
    std::lock_guard<std::mutex> lock(processMutex);
    return memoryAccessViolation;
}

std::uint32_t Process::getInvalidAddress() const {
    std::lock_guard<std::mutex> lock(processMutex);
    return invalidAddress;
}

std::string Process::getMemoryAccessViolationTime() const {
    std::lock_guard<std::mutex> lock(processMutex);
    return memoryAccessViolationTime;
}

Process::State Process::getState() const {
    std::lock_guard<std::mutex> lock(processMutex);
    return state;
}

void Process::setState(State newState) {
    std::lock_guard<std::mutex> lock(processMutex);
    state = newState;
}

bool Process::isFinished() const {
    std::lock_guard<std::mutex> lock(processMutex);
    return state == FINISHED;
}

int Process::getCpuCoreId() const {
    std::lock_guard<std::mutex> lock(processMutex);
    return cpuCoreId;
}

void Process::setCpuCoreId(int coreId) {
    std::lock_guard<std::mutex> lock(processMutex);
    cpuCoreId = coreId;
}

std::size_t Process::getInstructionCount() const {
    std::lock_guard<std::mutex> lock(processMutex);
    return instructionCount;
}

std::size_t Process::getCurrentInstruction() const {
    std::lock_guard<std::mutex> lock(processMutex);
    return instructionIndex;
}

std::uint64_t Process::getRemainingSleepTicks() const {
    std::lock_guard<std::mutex> lock(processMutex);
    return remainingSleepTicks;
}

std::vector<std::string> Process::getLogs() const {
    std::lock_guard<std::mutex> lock(processMutex);
    return logs;
}

std::unordered_map<std::string, std::uint16_t>
Process::getVariables() const {
    std::lock_guard<std::mutex> lock(processMutex);
    return variables;
}

std::uint16_t Process::clampValue(std::int64_t value) {
    if (value < 0) {
        return 0;
    }

    if (value > std::numeric_limits<std::uint16_t>::max()) {
        return std::numeric_limits<std::uint16_t>::max();
    }

    return static_cast<std::uint16_t>(value);
}

std::int64_t Process::getOperandValue(
    const Operand& operand,
    MemoryManager* memoryManager
) {
    if (!operand.isVariable) {
        return clampValue(operand.value);
    }

    const auto slot = variableSlots.find(operand.variableName);
    if (slot == variableSlots.end()) {
        return 0;
    }

    if (memoryManager != nullptr) {
        std::uint16_t value = 0;
        if (memoryManager->readWord(
            pid,
            static_cast<std::uint32_t>(slot->second * sizeof(std::uint16_t)),
            value
        )) {
            variables[operand.variableName] = value;
            return value;
        }
    }

    const auto found = variables.find(operand.variableName);

    if (found == variables.end()) {
        return 0;
    }

    return found->second;
}

bool Process::storeVariableValue(
    const std::string& name,
    std::uint16_t value,
    MemoryManager* memoryManager
) {
    const std::size_t maxVariables = std::min<std::size_t>(
        32,
        static_cast<std::size_t>(memorySize / sizeof(std::uint16_t))
    );
    auto slot = variableSlots.find(name);
    std::size_t slotIndex = 0;
    if (slot == variableSlots.end()) {
        if (variableSlots.size() >= maxVariables) {
            return false;
        }
        slotIndex = variableSlots.size();
    }
    else {
        slotIndex = slot->second;
    }

    if (memoryManager != nullptr
        && !memoryManager->writeWord(
            pid,
            static_cast<std::uint32_t>(slotIndex * sizeof(std::uint16_t)),
            value
        )) {
        return false;
    }

    if (slot == variableSlots.end()) {
        variableSlots.emplace(name, slotIndex);
    }
    variables[name] = value;
    return true;
}

void Process::executeNextInstruction(MemoryManager* memoryManager) {
    executeNextInstruction(memoryManager, nullptr);
}

void Process::executeNextInstruction(
    MemoryManager* memoryManager,
    SynchronizationManager* synchronizationManager
) {
    std::lock_guard<std::mutex> lock(processMutex);

    if (state == FINISHED || state == WAITING) {
        return;
    }

    const Instruction* nextInstruction = nextExecutableInstruction();

    if (nextInstruction == nullptr) {
        state = FINISHED;
        return;
    }

    state = RUNNING;
    const Instruction& instruction = *nextInstruction;

    if ((instruction.type == Instruction::READ
        || instruction.type == Instruction::WRITE)
        && (instruction.memoryAddress >= memorySize
            || memorySize - instruction.memoryAddress < 2)) {
        memoryAccessViolation = true;
        invalidAddress = instruction.memoryAddress;
        const std::time_t faultTime = std::time(nullptr);
        std::tm localTime{};
#ifdef _WIN32
        localtime_s(&localTime, &faultTime);
#else
        localtime_r(&faultTime, &localTime);
#endif
        std::ostringstream formattedTime;
        formattedTime << std::put_time(&localTime, "%H:%M:%S");
        memoryAccessViolationTime = formattedTime.str();
        state = FINISHED;
        logs.push_back("Memory access violation at "
            + formatAddress(invalidAddress));
        return;
    }

    if (instruction.type == Instruction::ACQUIRE) {
        if (semaphorePermitAcquired) {
            semaphorePermitAcquired = false;
        }
        else if (synchronizationManager == nullptr) {
            state = FINISHED;
            logs.push_back("Synchronization manager unavailable.");
        }
        else if (!synchronizationManager->tryAcquire(
            instruction.variable, instruction.semaphorePermits)) {
            if (!executionStack.empty()
                && executionStack.back().nextIndex > 0) {
                --executionStack.back().nextIndex;
            }
            blockedSemaphore = instruction.variable;
            blockedSemaphorePermits = instruction.semaphorePermits;
            state = WAITING;
            return;
        }
    }

    const std::size_t maxVariables = std::min<std::size_t>(
        32,
        static_cast<std::size_t>(memorySize / sizeof(std::uint16_t))
    );
    auto assignVariable = [&](const std::string& name, std::uint16_t value) {
        const bool alreadyAllocated = variableSlots.find(name) != variableSlots.end();
        if (!alreadyAllocated && variableSlots.size() >= maxVariables) {
            return;
        }
        if (!storeVariableValue(name, value, memoryManager)) {
            state = FINISHED;
            logs.push_back("Unable to update process symbol table.");
        }
    };

    switch (instruction.type) {
    case Instruction::PRINT:
        if (instruction.printVariable.empty()) {
            logs.push_back(instruction.text);
        }
        else {
            logs.push_back(
                instruction.text
                + std::to_string(
                    getOperandValue(
                        Operand(instruction.printVariable), memoryManager
                    )
                )
            );
        }
        break;

    case Instruction::DECLARE:
        assignVariable(instruction.variable, clampValue(instruction.value));
        break;

    case Instruction::ADD: {
        const std::int64_t first =
            getOperandValue(instruction.operand1, memoryManager);
        const std::int64_t second =
            getOperandValue(instruction.operand2, memoryManager);

        assignVariable(instruction.variable, clampValue(first + second));
        break;
    }

    case Instruction::SUBTRACT: {
        const std::int64_t first =
            getOperandValue(instruction.operand1, memoryManager);
        const std::int64_t second =
            getOperandValue(instruction.operand2, memoryManager);

        assignVariable(instruction.variable, clampValue(first - second));
        break;
    }

    case Instruction::READ: {
        if (memoryManager == nullptr) {
            state = FINISHED;
            logs.push_back("Memory manager unavailable for READ.");
            break;
        }

        std::uint16_t value = 0;

        if (!memoryManager->readWord(
            pid,
            instruction.memoryAddress,
            value
        )) {
            state = FINISHED;
            logs.push_back("Backing-store read failed.");
            break;
        }

        assignVariable(instruction.variable, value);
        break;
    }

    case Instruction::WRITE: {
        if (memoryManager == nullptr) {
            state = FINISHED;
            logs.push_back("Memory manager unavailable for WRITE.");
            break;
        }

        const std::int64_t value =
            getOperandValue(instruction.operand1, memoryManager);

        if (!memoryManager->writeWord(
            pid,
            instruction.memoryAddress,
            clampValue(value)
        )) {
            state = FINISHED;
            logs.push_back("Backing-store write failed.");
            break;
        }
        break;
    }

    case Instruction::SLEEP:
        remainingSleepTicks = instruction.sleepTicks;

        if (remainingSleepTicks > 0) {
            state = WAITING;
        }
        break;

    case Instruction::SEMAPHORE_DECLARE:
        if (synchronizationManager == nullptr
            || !synchronizationManager->declareSemaphore(
                instruction.variable, instruction.semaphorePermits)) {
            logs.push_back("Semaphore declaration failed: "
                + instruction.variable);
        }
        break;

    case Instruction::ACQUIRE:
        blockedSemaphore.clear();
        blockedSemaphorePermits = 0;
        break;

    case Instruction::RELEASE:
        if (synchronizationManager == nullptr
            || !synchronizationManager->release(
                instruction.variable, instruction.semaphorePermits)) {
            logs.push_back("Semaphore release failed: "
                + instruction.variable);
        }
        break;

    case Instruction::FOR:
        break;
    }

    ++instructionIndex;

    if (instructionIndex >= instructionCount && state != WAITING) {
        state = FINISHED;
    }
}

bool Process::tryResumeFromSemaphore(
    SynchronizationManager* synchronizationManager
) {
    std::lock_guard<std::mutex> lock(processMutex);
    if (state != WAITING || blockedSemaphore.empty()
        || synchronizationManager == nullptr
        || !synchronizationManager->tryAcquire(
            blockedSemaphore, blockedSemaphorePermits)) {
        return false;
    }
    blockedSemaphore.clear();
    blockedSemaphorePermits = 0;
    semaphorePermitAcquired = true;
    state = READY;
    return true;
}

Process::SleepTickResult Process::tickSleep() {
    std::lock_guard<std::mutex> lock(processMutex);

    if (state != WAITING || remainingSleepTicks == 0) {
        return SleepTickResult::UNCHANGED;
    }

    --remainingSleepTicks;

    if (remainingSleepTicks != 0) {
        return SleepTickResult::UNCHANGED;
    }

    if (instructionIndex >= instructionCount) {
        state = FINISHED;
        return SleepTickResult::FINISHED;
    }

    state = READY;
    return SleepTickResult::BECAME_READY;
}
