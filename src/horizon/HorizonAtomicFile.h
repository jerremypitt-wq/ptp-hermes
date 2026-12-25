#pragma once

// A checked temporary file for the two radio node stores on the supported
// ESP32/LittleFS overlay. It never removes the destination before rename.
// The caller supplies the expected bytes again for an exact readback before
// commit. This does not prove power-loss durability, serialize other writers,
// authenticate data, or protect against corruption after the comparison.
#include "FSCommon.h"
#include "SPILock.h"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

namespace HorizonAtomicFile {

class CheckedTemp {
  public:
    explicit CheckedTemp(const char *destination) : destination_(destination)
    {
        if (!destination || destination[0] != '/')
            return;
        const int length = std::snprintf(temp_, sizeof(temp_), "%s.tmp", destination);
        if (length < 0 || static_cast<size_t>(length) >= sizeof(temp_))
            return;

        concurrency::LockGuard guard(spiLock);
        // Do not proceed if a known stale temporary file cannot be removed.
        if (FSCom.exists(temp_) && !FSCom.remove(temp_))
            return;
        file_ = FSCom.open(temp_, FILE_O_WRITE);
        if (!file_ || file_.isDirectory())
            return;
        state_ = State::Writing;
    }

    CheckedTemp(const CheckedTemp &) = delete;
    CheckedTemp &operator=(const CheckedTemp &) = delete;

    ~CheckedTemp()
    {
        // A failed write/verification must also close the open handle under the
        // shared filesystem lock, without invoking rename on the destination.
        concurrency::LockGuard guard(spiLock);
        if (file_)
            file_.close();
    }

    bool write(const uint8_t *data, size_t count)
    {
        if (state_ != State::Writing || (!data && count) || count > std::numeric_limits<size_t>::max() - written_) {
            state_ = State::Failed;
            return false;
        }
        if (count) {
            concurrency::LockGuard guard(spiLock);
            if (file_.write(data, count) != count) {
                state_ = State::Failed;
                return false;
            }
        }
        written_ += count;
        return true;
    }

    bool beginVerify()
    {
        if (state_ != State::Writing)
            return false;
        concurrency::LockGuard guard(spiLock);
        file_.close();
        file_ = FSCom.open(temp_, FILE_O_READ);
        if (!file_ || file_.isDirectory() || file_.size() != written_) {
            state_ = State::Failed;
            return false;
        }
        state_ = State::Reading;
        return true;
    }

    bool compare(const uint8_t *expected, size_t count)
    {
        if (state_ != State::Reading || (!expected && count) || compared_ > written_ || count > written_ - compared_) {
            state_ = State::Failed;
            return false;
        }
        uint8_t buffer[128];
        concurrency::LockGuard guard(spiLock);
        while (count) {
            const size_t amount = count < sizeof(buffer) ? count : sizeof(buffer);
            if (file_.read(buffer, amount) != amount || std::memcmp(buffer, expected, amount) != 0) {
                state_ = State::Failed;
                return false;
            }
            expected += amount;
            compared_ += amount;
            count -= amount;
        }
        return true;
    }

    bool commit()
    {
        {
            concurrency::LockGuard guard(spiLock);
            if (state_ != State::Reading || compared_ != written_ || !file_ || file_.size() != written_) {
                state_ = State::Failed;
                return false;
            }
            file_.close();
            state_ = State::Finished;
        }
        // renameFile takes spiLock itself; never nest that lock here.
        return renameFile(temp_, destination_);
    }

  private:
    enum class State { Failed, Writing, Reading, Finished };
    const char *destination_;
    char temp_[192]{};
    File file_;
    size_t written_ = 0;
    size_t compared_ = 0;
    State state_ = State::Failed;
};

} // namespace HorizonAtomicFile
