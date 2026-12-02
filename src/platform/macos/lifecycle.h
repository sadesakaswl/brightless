#pragma once
#include <functional>

class BrightlessController;
class QWindow;

namespace brightless::macos {
void watchDisplayWake(BrightlessController &controller);
void watchDockReopen(QWindow &window, std::function<void()> activate);
}
