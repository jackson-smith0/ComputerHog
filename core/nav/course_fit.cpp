#include "core/nav/course.hpp"

namespace hog {

// FIT courses are read in a later step (shared FIT reader).
std::optional<Course> parse_course_fit(std::span<const std::uint8_t>) { return std::nullopt; }

}  // namespace hog
