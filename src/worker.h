#pragma once
#include <thread>

namespace sf {
// a thread of ours. When the game ends, ViceHook unloads nothing and such a thread is still "joinable": std::thread's
// destructor would then end the process with an error
struct Worker : std::thread {
    using std::thread::thread;
    using std::thread::operator=;
    ~Worker() {
        if (joinable()) detach();
    }
};
}  // namespace sf
