
#ifndef PROCESS_H
#define PROCESS_H

#include <cstdint>
#include <cstddef>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

class MemoryManager;
class SynchronizationManager;

struct Operand {
    bool isVariable;
    std::string variableName;
    std::int64_t value;

    Operand();
    Operand(std::int64_t value);
    Operand(const std::string& variableName);
};

struct Instruction {
    enum Type {
        PRINT,
        DECLARE,
        ADD,
        SUBTRACT,
        SLEEP,
        FOR,
        READ,
        WRITE,
        SEMAPHORE_DECLARE,
        ACQUIRE,
        RELEASE
    };

    Type type;
    std::string text;
    std::string variable;
    std::string printVariable;
    Operand operand1;
    Operand operand2;
    std::int64_t value;
    std::uint64_t sleepTicks;
    std::uint64_t semaphorePermits;
    std::uint64_t repeatCount;
    std::uint32_t memoryAddress;
    std::vector<Instruction> body;

    Instruction();

    static Instruction makePrint(const std::string& message);
    static Instruction makePrintVariable(
        const std::string& prefix,
        const std::string& variable
    );
    static Instruction makeDeclare(const std::string& variable, std::int64_t value);
    static Instruction makeAdd(
        const std::string& destination,
        const Operand& first,
        const Operand& second
    );
    static Instruction makeSubtract(
        const std::string& destination,
        const Operand& first,
        const Operand& second
    );
    static Instruction makeSleep(std::uint64_t ticks);
    static Instruction makeRead(
        const std::string& variable,
        std::uint32_t address
    );
    static Instruction makeWrite(
        std::uint32_t address,
        const Operand& value
    );
    static Instruction makeSemaphore(
        Type type,
        const std::string& name,
        std::uint64_t permits
    );
    static Instruction makeFor(
        const std::vector<Instruction>& instructions,
        std::uint64_t repeats
    );
};

class Process {
public:
    enum State {
        READY,
        RUNNING,
        WAITING,
        FINISHED
    };

    enum class SleepTickResult {
        UNCHANGED,
        BECAME_READY,
        FINISHED
    };

    Process(
        const std::string& name,
        const std::vector<Instruction>& instructions,
        std::uint64_t memorySize = 256,
        bool allowOversizedMemory = false
    );

    const std::string& getName() const;
    const std::string& getCreatedAt() const;
    std::uint64_t getPid() const;
    std::uint64_t getMemorySize() const;
    bool allowsOversizedMemory() const;

    std::uint64_t getNextMemoryPage(std::uint64_t frameSize) const;
    bool isNextMemoryAccessValid() const;

    bool hasMemoryAccessViolation() const;
    std::uint32_t getInvalidAddress() const;
    std::string getMemoryAccessViolationTime() const;

    State getState() const;
    void setState(State newState);
    bool isFinished() const;
    int getCpuCoreId() const;
    void setCpuCoreId(int coreId);

    std::size_t getInstructionCount() const;
    std::size_t getCurrentInstruction() const;
    std::uint64_t getRemainingSleepTicks() const;

    std::vector<std::string> getLogs() const;
    std::unordered_map<std::string, std::uint16_t> getVariables() const;

    void executeNextInstruction(MemoryManager* memoryManager = nullptr);
    void executeNextInstruction(
        MemoryManager* memoryManager,
        SynchronizationManager* synchronizationManager
    );
    bool tryResumeFromSemaphore(
        SynchronizationManager* synchronizationManager
    );
    SleepTickResult tickSleep();

private:
    std::string name;
    std::string createdAt;
    std::uint64_t pid;
    std::uint64_t memorySize;
    bool allowOversizedMemory_;

    bool memoryAccessViolation;
    std::uint32_t invalidAddress;
    std::string memoryAccessViolationTime;

    State state;
    int cpuCoreId;

    struct ExecutionFrame {
        const std::vector<Instruction>* body;
        std::size_t nextIndex;
        std::uint64_t repeatsRemaining;
    };

    std::vector<Instruction> instructions;
    std::vector<ExecutionFrame> executionStack;

    std::unordered_map<std::string, std::uint16_t> variables;
    std::unordered_map<std::string, std::size_t> variableSlots;
    std::vector<std::string> logs;

    std::size_t instructionIndex;
    std::size_t instructionCount;
    std::uint64_t remainingSleepTicks;
    std::string blockedSemaphore;
    std::uint64_t blockedSemaphorePermits;
    bool semaphorePermitAcquired;

    mutable std::mutex processMutex;

    const Instruction* nextExecutableInstruction();
    const Instruction* peekNextExecutableInstruction() const;

    static std::size_t countExecutableInstructions(
        const std::vector<Instruction>& source
    );

    std::int64_t getOperandValue(
        const Operand& operand,
        MemoryManager* memoryManager
    );
    bool storeVariableValue(
        const std::string& name,
        std::uint16_t value,
        MemoryManager* memoryManager
    );

    static std::uint16_t clampValue(std::int64_t value);
};

#endif
