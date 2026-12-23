// Feed sources.bin on stdin. Write Vulkan GLSL under the current private build directory.
#include "play-glsl.h"
#include <iostream>

int main() {
  std::string record;
  bool vertex = true;
  while (std::getline(std::cin, record, '\0')) {
    if (!vertex)
      TEST(record.size() > 16 && record.find_first_not_of("0123456789abcdef") == 16);
    const auto path = vertex ? "main.vert" : record.substr(0, 16) + ".frag";
    const auto body = play_glsl(record.c_str() + (vertex ? 0 : 16), vertex);
    FILE* file = fopen(path.c_str(), "wb");
    TEST(file && fwrite(body.data(), 1, body.size(), file) == body.size() && !fclose(file));
    vertex = false;
  }
  TEST(!vertex && std::cin.eof());
}
