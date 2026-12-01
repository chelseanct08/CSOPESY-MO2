#ifndef SYNCHRONIZATION_MANAGER_H
#define SYNCHRONIZATION_MANAGER_H

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

class SynchronizationManager {
public:
    bool declareSemaphore(const std::string& name, std::uint64_t permits);
    bool tryAcquire(const std::string& name, std::uint64_t permits);
    bool release(const std::string& name, std::uint64_t permits);

private:
    std::mutex mutex_;
    std::unordered_map<std::string, std::uint64_t> semaphores_;
};

#endif
