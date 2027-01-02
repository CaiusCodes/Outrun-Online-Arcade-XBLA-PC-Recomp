// The in-game screen for the extra courses on Linux and macOS, without its drawing (src/courses_prompt.cpp): its pages, what
// each choice does, and the work behind it on a thread of its own, so the picture never waits (docs/LINUX-COURSES.md).
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace outrun::courses {

class Screen {
 public:
  struct Row {
    std::string text, detail;  // `detail`: smaller, at the row's right end
  };
  struct View {
    std::string title, body, note;  // `note`: a second paragraph, such as the path chosen
    std::vector<Row> rows;
    int choice = 0;
    int percent = -1;  // of the work under way, -1: none
    std::string back;  // what the Back prompt says
    bool closed = false, restart = false;  // the player left; and wants the game started again
  };
  // `places`: where to look for copies and to start from; the usual ones when empty.
  explicit Screen(std::filesystem::path resources, std::vector<std::filesystem::path> places = {}, uint64_t smallest_image = uint64_t(50) << 20);
  ~Screen();
  Screen(const Screen&) = delete;
  Screen& operator=(const Screen&) = delete;

  View Look() const;
  void Choose(int row);  // the row under the mouse
  void Move(int rows);   // up and down
  void Accept();
  void Back();
  // For tests: waits until no work is under way.
  void Wait() const;

 private:
  struct Core;
  std::shared_ptr<Core> core_;
};

}  // namespace outrun::courses
