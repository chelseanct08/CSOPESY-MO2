
#ifndef MEMORY_MANAGER_H
#define MEMORY_MANAGER_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

class MemoryManager {
public:
    MemoryManager(std::uint64_t totalBytes, std::uint64_t frameBytes);
    ~MemoryManager();

    bool allocate(std::uint64_t pid, std::uint64_t bytes);
    void release(std::uint64_t pid);
    void flushBackingStore() const;

    // Ensures that the requested virtual page is resident in a physical frame.
    bool accessPage(std::uint64_t pid, std::uint64_t page);

    // Reads and writes a uint16 value in a process's virtual memory.
    // The address must be within the process's allocated memory.
    bool readWord(
        std::uint64_t pid,
        std::uint32_t address,
        std::uint16_t& value
    );
    bool writeWord(
        std::uint64_t pid,
        std::uint32_t address,
        std::uint16_t value
    );

    bool isValidAddress(
        std::uint64_t pid,
        std::uint32_t address
    ) const;

    std::uint64_t totalBytes() const;
    std::uint64_t usedBytes() const;
    std::uint64_t freeBytes() const;
    std::uint64_t pageIns() const;
    std::uint64_t pageOuts() const;
    std::uint64_t frameBytes() const;

    std::size_t activeProcesses() const;
    std::size_t residentPages(std::uint64_t pid) const;

    std::string backingStorePath() const;

private:
    struct Frame {
        bool occupied = false;
        std::uint64_t pid = 0;
        std::uint64_t page = 0;
        std::uint64_t stamp = 0;
        std::vector<std::uint8_t> data;
        bool dirty = false;
    };

    std::uint64_t total_;
    std::uint64_t frameSize_;
    std::uint64_t clock_ = 0;
    std::uint64_t in_ = 0;
    std::uint64_t out_ = 0;

    mutable std::mutex mutex_;
    std::vector<Frame> frames_;
    std::unordered_map<std::uint64_t, std::uint64_t> allocations_;
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::vector<std::uint8_t>> backingPages_;

    std::string backing_ = "csopesy-backing-store.txt";
    mutable bool backingDirty_ = false;
    mutable std::chrono::steady_clock::time_point lastBackingSync_;

    void writeBackingStoreFileLocked() const;
    void maybeSyncBackingStoreLocked() const;
    bool accessPageLocked(std::uint64_t pid, std::uint64_t page);
    bool saveVictim(const Frame& frame);
    bool loadPage(Frame& frame, std::uint64_t pid, std::uint64_t page);
};

#endif
