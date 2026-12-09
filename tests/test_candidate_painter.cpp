#include "tipe/candidate_painter.hpp"
#include <cassert>
#include <algorithm>
#include <cairo/cairo.h>
#include <cmath>
#include <iostream>

static std::vector<unsigned char> render(const tipe::painter::Frame &frame) {
  auto *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
      std::ceil(frame.width * frame.scale_factor), std::ceil(frame.height * frame.scale_factor));
  auto *cr = cairo_create(surface);
  tipe::painter::paint(cr, frame, tipe::painter::Theme::Dark);
  cairo_surface_flush(surface);
  auto *data = cairo_image_surface_get_data(surface);
  std::vector<unsigned char> pixels(data, data +
      cairo_image_surface_get_stride(surface) * cairo_image_surface_get_height(surface));
  cairo_destroy(cr);
  cairo_surface_destroy(surface);
  return pixels;
}

int main() {
  using tipe::grid::Candidate;
  using tipe::painter::measure;
  for (double scale : {1.0, 1.25, 1.5, 2.0}) {
    const std::vector<std::string> mixed{"ok了", "ok里", "ok来"};
    auto frame = measure(mixed, "okl", false, 480, 100, 0, 0, 16, scale);
    assert(frame.layout.cells.size() == mixed.size());
    const auto actual = render(frame);
    // Extra room must not reveal a missing suffix or change its baseline.
    for (auto &cell : frame.layout.cells) {
      assert(!cell.elide);
      cell.text_rect.width += 16;
    }
    assert(actual == render(frame));
  }
  std::vector<Candidate> candidates = {
      {"你", 0}, {"你好", 0}, {"这是一个很长的候选文本", 0}, {"测试", 0},
      {"输入法", 0}, {"候选", 0}, {"窗口", 0}, {"布局", 0}, {"中文", 0}, {"拼音", 0},
      {"第十一项", 0}};
  auto compact = measure(candidates, "nihao", false, 480, 100, 0, 0, 16, 1.0);
  assert(!compact.layout.cells.empty());
  assert(compact.layout.rows == 1);
  assert(compact.width > 0 && compact.height > 0);
  assert(compact.preedit_rect.height == 0 && compact.footer_rect.height == 0);
  assert(compact.page_text.empty());
  assert(compact.height <= 16 + 12 + 16);
  // A compact row can fit fewer than its ten numbered candidates. Arrows
  // must scroll it to the selected item without creating additional rows
  // or renumbering that item to an unrelated selection key.
  for (int selected = 0; selected < 10; ++selected) {
    auto moved = measure(candidates, "nihao", false, 160, 100, selected);
    assert(!moved.expanded && moved.layout.rows == 1);
    const auto active = std::find_if(moved.layout.cells.begin(), moved.layout.cells.end(),
        [selected](const auto &cell) { return cell.candidate_index == static_cast<size_t>(selected); });
    assert(active != moved.layout.cells.end());
    const char digit = selected == 9 ? '0' : '1' + selected;
    assert(tipe::painter::select_label(moved, digit) == static_cast<size_t>(selected));
    assert(tipe::painter::hit_test(moved, active->rect.x + 1, active->rect.y + 1) == static_cast<size_t>(selected));
    assert(moved.height == compact.height);
  }
  auto expanded = measure(candidates, "nihao", true, 480, 220, 2, 0, 18, 2.0);
  assert(expanded.layout.cells.size() >= 2);
  assert(expanded.layout.rows >= 2);
  assert(expanded.width <= 480 && expanded.height <= 220);
  const auto &cell = expanded.layout.cells.front();
  assert(tipe::painter::hit_test(expanded, static_cast<int>((cell.rect.x + 1) * expanded.scale_factor),
                                 static_cast<int>((cell.rect.y + 1) * expanded.scale_factor)) == cell.candidate_index);
  assert(tipe::painter::select_label(expanded, '1') == expanded.layout.cells.front().candidate_index);

  std::vector<std::string> empty;
  const auto preedit_only = measure(empty, "suspendedpinyin", false, 480, 100);
  assert(preedit_only.width > 100 && preedit_only.preedit_rect.height > 0);

  using tipe::painter::Theme;
  struct Appearance {
    Theme theme;
    unsigned background, selection;
    const char *compact_path, *expanded_path;
  };
  for (const auto &appearance : {
      Appearance{Theme::Dark, 0xff151515, 0xff353535,
                 "/tmp/tipe-dark-compact.png", "/tmp/tipe-candidate-painter.png"},
      Appearance{Theme::WarmLight, 0xfffaf7f1, 0xffe9e6dc,
                 "/tmp/tipe-warm-compact.png", "/tmp/tipe-warm-expanded.png"}}) {
    for (const auto *frame : {&compact, &expanded}) {
      const int scale = static_cast<int>(frame->scale_factor);
      auto *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
          frame->width * scale, frame->height * scale);
      auto *cr = cairo_create(surface);
      tipe::painter::paint(cr, *frame, appearance.theme);
      assert(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
      cairo_surface_flush(surface);
      const auto *pixels = reinterpret_cast<const unsigned *>(cairo_image_surface_get_data(surface));
      const int stride = cairo_image_surface_get_stride(surface) / 4;
      const auto active = std::find_if(frame->layout.cells.begin(), frame->layout.cells.end(),
          [frame](const auto &cell) { return static_cast<int>(cell.candidate_index) == frame->selected; });
      assert(active != frame->layout.cells.end());
      const auto &rect = active->rect;
      const int x = (rect.x + rect.width / 2) * scale;
      assert(pixels[stride * ((rect.y + 3) * scale) + x] == appearance.selection);
      const int panel_x = frame->width * scale / 2;
      assert(pixels[stride * (2 * scale) + panel_x] == appearance.background);
      const char *path = frame->expanded ? appearance.expanded_path : appearance.compact_path;
      assert(cairo_surface_write_to_png(surface, path) == CAIRO_STATUS_SUCCESS);
      cairo_destroy(cr);
      cairo_surface_destroy(surface);
    }
  }
  std::cout << "candidate painter measure/paint/hit tests passed\n";
}
