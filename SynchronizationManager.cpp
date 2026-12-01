#include "SynchronizationManager.h"

#include <limits>

bool SynchronizationManager::declareSemaphore(
    const std::string& name,
    std::uint64_t permits
) {
    if (name.empty() || permits == 0) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    return semaphores_.emplace(name, permits).second;
}

bool SynchronizationManager::tryAcquire(
    const std::string& name,
    std::uint64_t permits
) {
    if (permits == 0) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = semaphores_.find(name);
    if (found == semaphores_.end() || found->second < permits) {
        return false;
    }
    found->second -= permits;
    return true;
}

bool SynchronizationManager::release(
    const std::string& name,
    std::uint64_t permits
) {
    if (permits == 0) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = semaphores_.find(name);
    if (found == semaphores_.end()
        || permits > std::numeric_limits<std::uint64_t>::max() - found->second) {
        return false;
    }
    found->second += permits;
    return true;
}
