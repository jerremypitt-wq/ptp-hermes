#pragma once
#include <cassert>
struct FakeLock {
    bool held = false;
    void lock() { assert(!held); held = true; }
    void unlock() { assert(held); held = false; }
};
extern FakeLock *spiLock;
namespace concurrency {
struct LockGuard {
    explicit LockGuard(FakeLock *lock) : lock_(lock) { lock_->lock(); }
    ~LockGuard() { lock_->unlock(); }
  private:
    FakeLock *lock_;
};
}
