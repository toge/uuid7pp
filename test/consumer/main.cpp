#include "uuid7pp.hpp"
#include <cstdint>
#include <string_view>

int main() {
  uuid7pp::generator::seed(42);
  auto const u = uuid7pp::generator::generate_at(uint64_t{1'700'000'000'000});
  char buf[36];
  uuid7pp::to_chars(u, buf);
  auto const parsed = uuid7pp::from_chars(std::string_view{buf, 36});
  if (!parsed || !(*parsed == u)) {
    return 1;
  }
  if (std::string_view{UUID7PP_VERSION}.empty()) {
    return 1;
  }
  return 0;
}
