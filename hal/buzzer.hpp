#pragma once

namespace hog {

// The device's beeper. The simulator prints, tests record.
class Buzzer {
 public:
  virtual ~Buzzer() = default;
  virtual void beep(int count) = 0;
};

}  // namespace hog
