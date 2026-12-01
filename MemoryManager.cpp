
#include "MemoryManager.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <utility>

MemoryManager::MemoryManager(
    std::uint64_t totalBytes,
    std::uint64_t frameBytes
)
    : total_(totalBytes),
    frameSize_(frameBytes) {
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

    std::ofstream store(backing_, std::ios::trunc);
    if (store) {
        store << "# CSOPESY simulated backing store\n";
    }
}

std::string MemoryManager::pageKey(
    std::uint64_t pid,
    std::uint64_t page
) {
    return std::to_string(pid) + ":" + std::to_string(page);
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

bool MemoryManager::writeBackingPage(
    std::uint64_t pid,
    std::uint64_t page,
    const std::vector<std::uint8_t>& data
) const {
    const std::filesystem::path original(backing_);
    const std::filesystem::path temporary = original.string() + ".tmp";
    std::ifstream input(backing_);
    std::vector<std::string> retained;
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream fields(line);
        std::string tag;
        std::uint64_t savedPid = 0;
        std::uint64_t savedPage = 0;
        if (fields >> tag >> savedPid >> savedPage
            && tag == "PAGE" && savedPid == pid && savedPage == page) {
            continue;
        }
        retained.push_back(line);
    }
    input.close();

    std::ofstream output(temporary, std::ios::trunc);
    if (!output) {
        return false;
    }
    output << "# CSOPESY simulated backing store\n";
    output << "# PAGE pid page hexadecimal_bytes\n";
    for (const std::string& retainedLine : retained) {
        if (!retainedLine.empty() && retainedLine.front() != '#') {
            output << retainedLine << '\n';
        }
    }
    output << "PAGE " << pid << ' ' << page << ' ' << std::hex
        << std::setfill('0');
    for (std::uint8_t byte : data) {
        output << std::setw(2) << static_cast<unsigned int>(byte);
    }
    output << std::dec << '\n';
    output.close();
    if (!output) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return false;
    }

    std::error_code error;
    std::filesystem::rename(temporary, original, error);
    if (error) {
        std::filesystem::remove(original, error);
        error.clear();
        std::filesystem::rename(temporary, original, error);
    }
    if (error) {
        std::filesystem::remove(temporary, error);
        return false;
    }
    return true;
}

bool MemoryManager::readBackingPage(
    std::uint64_t pid,
    std::uint64_t page,
    std::vector<std::uint8_t>& data
) const {
    std::ifstream input(backing_);
    std::string tag;
    std::uint64_t savedPid = 0;
    std::uint64_t savedPage = 0;
    std::string bytes;
    while (input >> tag) {
        if (tag[0] == '#') {
            std::string rest;
            std::getline(input, rest);
            continue;
        }
        if (tag != "PAGE" || !(input >> savedPid >> savedPage >> bytes)) {
            std::string rest;
            std::getline(input, rest);
            continue;
        }
        if (savedPid != pid || savedPage != page) {
            continue;
        }
        if (bytes.size() % 2 != 0) {
            return false;
        }
        data.clear();
        data.reserve(bytes.size() / 2);
        for (std::size_t index = 0; index < bytes.size(); index += 2) {
            try {
                data.push_back(static_cast<std::uint8_t>(
                    std::stoul(bytes.substr(index, 2), nullptr, 16)));
            }
            catch (...) {
                return false;
            }
        }
        return true;
    }
    return false;
}

bool MemoryManager::eraseBackingPage(
    std::uint64_t pid,
    std::uint64_t page
) const {
    const std::filesystem::path original(backing_);
    const std::filesystem::path temporary = original.string() + ".tmp";
    std::ifstream input(backing_);
    std::ofstream output(temporary, std::ios::trunc);
    if (!output) {
        return false;
    }
    output << "# CSOPESY simulated backing store\n";
    output << "# PAGE pid page hexadecimal_bytes\n";
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream fields(line);
        std::string tag;
        std::uint64_t savedPid = 0;
        std::uint64_t savedPage = 0;
        if (fields >> tag >> savedPid >> savedPage
            && tag == "PAGE" && savedPid == pid && savedPage == page) {
            continue;
        }
        if (!line.empty() && line.front() != '#') {
            output << line << '\n';
        }
    }
    input.close();
    output.close();
    if (!output) {
        return false;
    }
    std::error_code error;
    std::filesystem::rename(temporary, original, error);
    if (error) {
        std::filesystem::remove(original, error);
        error.clear();
        std::filesystem::rename(temporary, original, error);
    }
    return !error;
}

bool MemoryManager::saveVictim(const Frame& frame) {
    if (!frame.occupied) {
        return true;
    }
    if (!writeBackingPage(frame.pid, frame.page, frame.data)) {
        return false;
    }
    ++out_;
    return true;
}

bool MemoryManager::loadPage(
    Frame& frame,
    std::uint64_t pid,
    std::uint64_t page
) {
    frame.data.assign(static_cast<std::size_t>(frameSize_), 0);
    std::vector<std::uint8_t> storedPage;
    if (readBackingPage(pid, page, storedPage)) {
        const std::size_t copySize = std::min(
            frame.data.size(),
            storedPage.size()
        );
        std::copy_n(
            storedPage.begin(),
            copySize,
            frame.data.begin()
        );
        if (!eraseBackingPage(pid, page)) {
            return false;
        }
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

    const std::filesystem::path original(backing_);
    const std::filesystem::path temporary = original.string() + ".tmp";
    std::ifstream input(backing_);
    std::ofstream output(temporary, std::ios::trunc);
    if (output) {
        output << "# CSOPESY simulated backing store\n";
        output << "# PAGE pid page hexadecimal_bytes\n";
        std::string line;
        while (std::getline(input, line)) {
            std::istringstream fields(line);
            std::string tag;
            std::uint64_t savedPid = 0;
            std::uint64_t savedPage = 0;
            if (fields >> tag >> savedPid >> savedPage
                && tag == "PAGE" && savedPid == pid) {
                continue;
            }
            if (!line.empty() && line.front() != '#') {
                output << line << '\n';
            }
        }
        input.close();
        output.close();
        std::error_code error;
        std::filesystem::rename(temporary, original, error);
        if (error) {
            std::filesystem::remove(original, error);
            error.clear();
            std::filesystem::rename(temporary, original, error);
        }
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
