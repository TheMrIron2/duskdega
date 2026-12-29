#pragma once

namespace ps3::presentTrace {

// Main thread. A count of zero ends the current capture early.
void command(int count);
bool active();

enum class Completion { None, Saved, Failed };
Completion poll();

} // namespace ps3::presentTrace
