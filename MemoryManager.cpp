
#include "MemoryManager.h"

#include <algorithm>
#include <fstream>
#include <limits>
#include <utility>

MemoryManager::MemoryManager(
    std::uint64_t totalBytes,
    std::uint64_t frameBytes
)
    : total_(totalBytes),
    frameSize_(frameBytes),
    lastBackingSync_(std::chrono::steady_clock::now()) {
    if (frameSize_ == 0
        || total_ == 0
        || total_ % frameSize_ != 0
        || total_ / frameSize_ >
        static_cast<std::uint64_t>(
            std::numeric_limits<std::size_t>::max()
            )) {
        total_ = 0;
        frameSize_ = 0;
        return;
    }

    frames_.resize(static_cast<std::size_t>(total_ / frameSize_));

    for (Frame& frame : frames_) {
        frame.data.resize(static_cast<std::size_t>(frameSize_), 0);
    }

    writeBackingStoreFileLocked();
}

MemoryManager::~MemoryManager() {
    flushBackingStore();
}

void MemoryManager::writeBackingStoreFileLocked() const {
    std::ofstream output(backing_, std::ios::out | std::ios::trunc);
    if (!output) {
        return;
    }

    static constexpr char hexDigits[] = "0123456789abcdef";
    std::string buffer;
    buffer.reserve(
        80 + backingPages_.size() * (32 + static_cast<std::size_t>(frameSize_) * 2)
    );
    buffer += "# CSOPESY simulated backing store\n";
    buffer += "# PAGE pid page hexadecimal_bytes\n";

    for (const auto& entry : backingPages_) {
        buffer += "PAGE ";
        buffer += std::to_string(entry.first.first);
        buffer += ' ';
        buffer += std::to_string(entry.first.second);
        buffer += ' ';
        for (std::uint8_t byte : entry.second) {
            buffer.push_back(hexDigits[(byte >> 4) & 0x0F]);
            buffer.push_back(hexDigits[byte & 0x0F]);
        }
        buffer.push_back('\n');
    }

    output.write(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    backingDirty_ = false;
    lastBackingSync_ = std::chrono::steady_clock::now();
}

void MemoryManager::maybeSyncBackingStoreLocked() const {
    backingDirty_ = true;
    const auto now = std::chrono::steady_clock::now();
    if (now - lastBackingSync_ >= std::chrono::milliseconds(100)) {
        writeBackingStoreFileLocked();
    }
}

void MemoryManager::flushBackingStore() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (backingDirty_) {
        writeBackingStoreFileLocked();
    }
}

bool MemoryManager::allocate(
    std::uint64_t pid,
    std::uint64_t bytes
) {
    std::lock_guard<std::mutex> lock(mutex_);

    if (frameSize_ == 0
        || bytes < 64
        || bytes > 65536
        || (bytes & (bytes - 1)) != 0
        ) {
        return false;
    }

    auto existing = allocations_.find(pid);
    if (existing != allocations_.end()) {
        return existing->second == bytes;
    }

    allocations_[pid] = bytes;
    return true;
}

bool MemoryManager::saveVictim(const Frame& frame) {
    if (!frame.occupied) {
        return true;
    }
    backingPages_[{frame.pid, frame.page}] = frame.data;
    ++out_;
    maybeSyncBackingStoreLocked();
    return true;
}

bool MemoryManager::loadPage(
    Frame& frame,
    std::uint64_t pid,
    std::uint64_t page
) {
    frame.data.assign(static_cast<std::size_t>(frameSize_), 0);
    const auto found = backingPages_.find({pid, page});
    if (found != backingPages_.end()) {
        const std::size_t copySize = std::min(
            frame.data.size(),
            found->second.size()
        );
        std::copy_n(
            found->second.begin(),
            copySize,
            frame.data.begin()
        );
        backingPages_.erase(found);
        maybeSyncBackingStoreLocked();
    }
    return true;
}

bool MemoryManager::accessPageLocked(
    std::uint64_t pid,
    std::uint64_t page
) {
    auto allocation = allocations_.find(pid);

    if (allocation == allocations_.end()
        || frameSize_ == 0
        || page >= (allocation->second + frameSize_ - 1) / frameSize_) {
        return false;
    }

    ++clock_;

    for (Frame& frame : frames_) {
        if (frame.occupied
            && frame.pid == pid
            && frame.page == page) {
            frame.stamp = clock_;
            return true;
        }
    }

    Frame* target = nullptr;

    for (Frame& frame : frames_) {
        if (!frame.occupied) {
            target = &frame;
            break;
        }
    }

    if (target == nullptr) {
        if (frames_.empty()) {
            return false;
        }

        target = &*std::min_element(
            frames_.begin(),
            frames_.end(),
            [](const Frame& first, const Frame& second) {
                return first.stamp < second.stamp;
            }
        );

        if (!saveVictim(*target)) {
            return false;
        }
    }

    if (!loadPage(*target, pid, page)) {
        return false;
    }

    target->occupied = true;
    target->pid = pid;
    target->page = page;
    target->stamp = clock_;
    target->dirty = false;

    ++in_;
    return true;
}

bool MemoryManager::accessPage(
    std::uint64_t pid,
    std::uint64_t page
) {
    std::lock_guard<std::mutex> lock(mutex_);
    return accessPageLocked(pid, page);
}

bool MemoryManager::isValidAddress(
    std::uint64_t pid,
    std::uint32_t address
) const {
    std::lock_guard<std::mutex> lock(mutex_);

    auto allocation = allocations_.find(pid);

    return allocation != allocations_.end()
        && static_cast<std::uint64_t>(address) < allocation->second
        && allocation->second -
        static_cast<std::uint64_t>(address) >= 2;
}

bool MemoryManager::readWord(
    std::uint64_t pid,
    std::uint32_t address,
    std::uint16_t& value
) {
    std::lock_guard<std::mutex> lock(mutex_);

    auto allocation = allocations_.find(pid);

    if (allocation == allocations_.end()
        || static_cast<std::uint64_t>(address) >= allocation->second
        || allocation->second - static_cast<std::uint64_t>(address) < 2
        || frameSize_ == 0) {
        return false;
    }

    const std::uint64_t firstAddress = address;
    const std::uint64_t secondAddress = firstAddress + 1;
    const std::uint64_t firstPage = firstAddress / frameSize_;
    const std::uint64_t secondPage = secondAddress / frameSize_;

    if (!accessPageLocked(pid, firstPage)) {
        return false;
    }

    const std::size_t firstOffset =
        static_cast<std::size_t>(firstAddress % frameSize_);
    const std::size_t secondOffset =
        static_cast<std::size_t>(secondAddress % frameSize_);

    Frame* firstFrame = nullptr;
    for (Frame& frame : frames_) {
        if (frame.occupied && frame.pid == pid && frame.page == firstPage) {
            firstFrame = &frame;
            break;
        }
    }
    if (firstFrame == nullptr) {
        return false;
    }
    const std::uint16_t low = firstFrame->data[firstOffset];
    if (firstPage != secondPage
        && !accessPageLocked(pid, secondPage)) {
        return false;
    }
    Frame* secondFrame = nullptr;
    for (Frame& frame : frames_) {
        if (frame.occupied && frame.pid == pid && frame.page == secondPage) {
            secondFrame = &frame;
            break;
        }
    }
    if (secondFrame == nullptr) {
        return false;
    }
    const std::uint16_t high = secondFrame->data[secondOffset];

    value = static_cast<std::uint16_t>(low | (high << 8));
    return true;
}

bool MemoryManager::writeWord(
    std::uint64_t pid,
    std::uint32_t address,
    std::uint16_t value
) {
    std::lock_guard<std::mutex> lock(mutex_);

    auto allocation = allocations_.find(pid);

    if (allocation == allocations_.end()
        || static_cast<std::uint64_t>(address) >= allocation->second
        || allocation->second - static_cast<std::uint64_t>(address) < 2
        || frameSize_ == 0) {
        return false;
    }

    const std::uint64_t firstAddress = address;
    const std::uint64_t secondAddress = firstAddress + 1;
    const std::uint64_t firstPage = firstAddress / frameSize_;
    const std::uint64_t secondPage = secondAddress / frameSize_;

    if (!accessPageLocked(pid, firstPage)) {
        return false;
    }

    const std::size_t firstOffset =
        static_cast<std::size_t>(firstAddress % frameSize_);
    const std::size_t secondOffset =
        static_cast<std::size_t>(secondAddress % frameSize_);
    Frame* firstFrame = nullptr;
    for (Frame& frame : frames_) {
        if (frame.occupied && frame.pid == pid && frame.page == firstPage) {
            firstFrame = &frame;
            break;
        }
    }
    if (firstFrame == nullptr) {
        return false;
    }
    firstFrame->data[firstOffset] = static_cast<std::uint8_t>(value & 0xFF);
    firstFrame->dirty = true;
    if (firstPage != secondPage
        && !accessPageLocked(pid, secondPage)) {
        return false;
    }
    Frame* secondFrame = nullptr;
    for (Frame& frame : frames_) {
        if (frame.occupied && frame.pid == pid && frame.page == secondPage) {
            secondFrame = &frame;
            break;
        }
    }
    if (secondFrame == nullptr) {
        return false;
    }
    secondFrame->data[secondOffset] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    secondFrame->dirty = true;

    return true;
}

void MemoryManager::release(std::uint64_t pid) {
    std::lock_guard<std::mutex> lock(mutex_);

    allocations_.erase(pid);

    for (Frame& frame : frames_) {
        if (frame.occupied && frame.pid == pid) {
            frame = Frame{};
            frame.data.assign(static_cast<std::size_t>(frameSize_), 0);
        }
    }

    bool removed = false;
    for (auto it = backingPages_.lower_bound({pid, 0});
        it != backingPages_.end() && it->first.first == pid;) {
        it = backingPages_.erase(it);
        removed = true;
    }
    if (removed) {
        maybeSyncBackingStoreLocked();
    }
}

std::uint64_t MemoryManager::totalBytes() const {
    return total_;
}

std::uint64_t MemoryManager::usedBytes() const {
    std::lock_guard<std::mutex> lock(mutex_);

    std::uint64_t used = 0;

    for (const Frame& frame : frames_) {
        if (frame.occupied) {
            used += frameSize_;
        }
    }

    return used;
}

std::uint64_t MemoryManager::freeBytes() const {
    const std::uint64_t used = usedBytes();
    return used > total_ ? 0 : total_ - used;
}

std::uint64_t MemoryManager::pageIns() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return in_;
}

std::uint64_t MemoryManager::pageOuts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return out_;
}

std::uint64_t MemoryManager::frameBytes() const {
    return frameSize_;
}

std::size_t MemoryManager::activeProcesses() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return allocations_.size();
}

std::size_t MemoryManager::residentPages(std::uint64_t pid) const {
    std::lock_guard<std::mutex> lock(mutex_);

    std::size_t count = 0;

    for (const Frame& frame : frames_) {
        if (frame.occupied && frame.pid == pid) {
            ++count;
        }
    }

    return count;
}

std::string MemoryManager::backingStorePath() const {
    return backing_;
}
