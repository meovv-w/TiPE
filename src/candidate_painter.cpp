#include "tipe/candidate_painter.hpp"

#include <pango/pangocairo.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>

namespace tipe::painter {
namespace {

struct Palette {
  unsigned background, outline, text, muted, selected, selected_outline,
      selected_label, divider;
};

constexpr Palette dark = {
    0x151515, 0x585858, 0xF3F3F2, 0xB3B3B3,
    0x353535, 0x818181, 0x202020, 0x4D4D4D};
constexpr Palette warm_light = {
    0xFAF7F1, 0x5F5B50, 0x262520, 0x625F56,
    0xE9E6DC, 0x5F5B50, 0xFFFDF7, 0xD8D5CC};

void set_color(cairo_t *cr, unsigned rgb, double alpha = 1) {
  cairo_set_source_rgba(cr, (rgb >> 16) / 255.0, ((rgb >> 8) & 255) / 255.0,
                        (rgb & 255) / 255.0, alpha);
}

Theme current_theme() {
  using Clock = std::chrono::steady_clock;
  // Re-read an external theme change on the next repaint after a short cache
  // interval. The settings file is never opened for every keystroke.
  thread_local Clock::time_point refresh_at{};
  thread_local Theme result = Theme::Dark;
  const auto now = Clock::now();
  if (now >= refresh_at) {
    result = read_theme();
    refresh_at = now + std::chrono::seconds(1);
  }
  return result;
}

struct LayoutHandle {
  PangoLayout *value;
  LayoutHandle() {
    // Shape in logical pixels for both measurement and painting. A scaled
    // Cairo context rounds glyph advances differently at each device scale.
    auto *context = pango_font_map_create_context(pango_cairo_font_map_get_default());
    value = pango_layout_new(context);
    g_object_unref(context);
    pango_layout_set_single_paragraph_mode(value, true);
  }
  ~LayoutHandle() { g_object_unref(value); }
  LayoutHandle(const LayoutHandle &) = delete;
  LayoutHandle &operator=(const LayoutHandle &) = delete;
};

PangoFontDescription *font(int pixels) {
  auto *d = pango_font_description_new();
  pango_font_description_set_family(d, "Sans");
  pango_font_description_set_absolute_size(
      d, static_cast<double>(std::clamp(pixels, 8, 96)) * PANGO_SCALE);
  return d;
}

struct Measurer {
  LayoutHandle layout;
  explicit Measurer(int pixels) {
    auto *d = font(pixels);
    pango_layout_set_font_description(layout.value, d);
    pango_font_description_free(d);
  }
  int width(const std::string &text) {
    pango_layout_set_text(layout.value, text.c_str(), static_cast<int>(text.size()));
    int w = 0, h = 0;
    pango_layout_get_pixel_size(layout.value, &w, &h);
    return std::max(1, w);
  }
};

void rounded(cairo_t *cr, double x, double y, double w, double h, double r) {
  r = std::min({r, w / 2.0, h / 2.0});
  cairo_new_sub_path(cr);
  cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
  cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
  cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
  cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
  cairo_close_path(cr);
}

void chevron(cairo_t *cr, double cx, double cy, double size, unsigned color, double alpha) {
  cairo_save(cr);
  set_color(cr, color, alpha);
  cairo_set_line_width(cr, std::max(1.0, size / 5.0));
  cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
  cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
  cairo_move_to(cr, cx - size / 2.0, cy - size / 4.0);
  cairo_line_to(cr, cx, cy + size / 4.0);
  cairo_line_to(cr, cx + size / 2.0, cy - size / 4.0);
  cairo_stroke(cr);
  cairo_restore(cr);
}

void draw_text(cairo_t *cr, const std::string &text, const grid::Rect &rect,
               int pixels, bool ellipsize, unsigned color,
               PangoAlignment alignment = PANGO_ALIGN_LEFT) {
  if (rect.width <= 0 || rect.height <= 0) return;
  LayoutHandle l;
  pango_layout_set_text(l.value, text.c_str(), static_cast<int>(text.size()));
  auto *d = font(pixels);
  pango_layout_set_font_description(l.value, d);
  pango_font_description_free(d);
  pango_layout_set_alignment(l.value, alignment);
  pango_layout_set_width(l.value, rect.width * PANGO_SCALE);
  pango_layout_set_height(l.value, -1);
  pango_layout_set_ellipsize(l.value,
      ellipsize ? PANGO_ELLIPSIZE_END : PANGO_ELLIPSIZE_NONE);
  int tw = 0, th = 0;
  pango_layout_get_pixel_size(l.value, &tw, &th);
  cairo_save(cr);
  cairo_rectangle(cr, rect.x, rect.y, rect.width, rect.height);
  cairo_clip(cr);
  set_color(cr, color);
  cairo_move_to(cr, rect.x, rect.y + std::max(0, (rect.height - th) / 2));
  pango_cairo_show_layout(cr, l.value);
  cairo_restore(cr);
}

void shift_layout(grid::Layout &l, int dy) {
  l.bounds.height += dy;
  for (auto &c : l.cells) {
    c.rect.y += dy;
    c.text_rect.y += dy;
  }
}

Frame make_frame(std::vector<std::string> texts, std::string preedit,
                 bool expanded, int available_width, int available_height,
                 int selected, size_t begin, int font_pixels,
                 double scale_factor) {
  Frame frame;
  frame.candidates = std::move(texts);
  frame.preedit = std::move(preedit);
  frame.expanded = expanded;
  frame.selected = selected;
  frame.font_pixels = std::clamp(font_pixels, 8, 96);
  frame.scale_factor = std::isfinite(scale_factor) && scale_factor > 0.0
                           ? std::clamp(scale_factor, 0.5, 8.0) : 1.0;
  const int aw = std::clamp(available_width, 1, 16384);
  const int ah = std::clamp(available_height, 1, 16384);
  Measurer metrics(frame.font_pixels);
  std::vector<grid::Candidate> measured;
  measured.reserve(frame.candidates.size());
  for (const auto &text : frame.candidates)
    measured.push_back({text, metrics.width(text)});

  const int line = frame.font_pixels + 12;
  const int header = expanded && !frame.preedit.empty() && ah >= 2 * line ? line : 0;
  const int footer = expanded && !frame.candidates.empty() && ah >= header + line + 28
                         ? std::max(18, frame.font_pixels + 2) : 0;
  frame.layout = grid::strip_layout(measured, expanded, aw,
      std::max(1, ah - header - footer), begin, selected, line);
  frame.begin = frame.layout.begin;
  if (header) shift_layout(frame.layout, header);
  frame.width = std::min(aw, std::max(1, frame.layout.bounds.width));
  if (frame.candidates.empty() && !frame.preedit.empty())
    frame.width = std::min(aw, std::max(frame.width, metrics.width(frame.preedit) + 12));
  frame.height = std::min(ah, std::max(1, frame.layout.bounds.height));
  if (header) frame.preedit_rect = {10, 1,
      std::max(0, frame.width - 20), header - 3};
  if (footer && (frame.layout.has_previous() || frame.layout.has_next())) {
    frame.page_text = std::to_string(frame.layout.begin + 1) + "–" +
                      std::to_string(frame.layout.end) + " / " +
                      std::to_string(frame.layout.total);
    frame.footer_rect = {10, frame.height,
        std::max(0, frame.width - 20), footer};
    frame.height = std::min(ah, frame.height + footer);
  }
  // An empty candidate list still needs a stable preedit surface.
  if (frame.layout.cells.empty() && !frame.preedit.empty()) {
    frame.height = std::min(ah, line + 6);
    frame.preedit_rect = {std::min(6, aw / 4), 0,
        std::max(1, frame.width - 2 * std::min(6, aw / 4)), frame.height};
    frame.footer_rect = {};
    frame.page_text.clear();
  }
  return frame;
}

} // namespace

Frame measure(std::span<const grid::Candidate> candidates, std::string preedit,
              bool expanded, int available_width, int available_height,
              int selected, size_t begin, int font_pixels,
              double scale_factor) {
  std::vector<std::string> text;
  text.reserve(candidates.size());
  for (const auto &candidate : candidates) text.push_back(candidate.text);
  return make_frame(std::move(text), std::move(preedit), expanded,
                    available_width, available_height, selected, begin,
                    font_pixels, scale_factor);
}

Frame measure(std::span<const std::string> candidates, std::string preedit,
              bool expanded, int available_width, int available_height,
              int selected, size_t begin, int font_pixels,
              double scale_factor) {
  return make_frame({candidates.begin(), candidates.end()}, std::move(preedit),
                    expanded, available_width, available_height, selected,
                    begin, font_pixels, scale_factor);
}

void paint(cairo_t *cr, const Frame &frame) {
  paint(cr, frame, current_theme());
}

void paint(cairo_t *cr, const Frame &frame, Theme theme) {
  if (!cr) return;
  const auto &palette = theme == Theme::WarmLight ? warm_light : dark;
  cairo_save(cr);
  cairo_scale(cr, frame.scale_factor, frame.scale_factor);
  rounded(cr, 0.5, 0.5, std::max(0, frame.width - 1),
          std::max(0, frame.height - 1), frame.expanded ? 10 : 8);
  set_color(cr, palette.background);
  cairo_fill_preserve(cr);
  set_color(cr, palette.outline);
  cairo_set_line_width(cr, 1.0);
  cairo_stroke(cr);
  if (frame.preedit_rect.height > 0) {
    const bool header = frame.expanded && !frame.layout.cells.empty();
    draw_text(cr, frame.preedit, frame.preedit_rect,
              frame.font_pixels - (header ? 2 : 0), true,
              header ? palette.muted : palette.text);
    if (header && frame.preedit_rect.width > 0) {
      const auto &rect = frame.preedit_rect;
      const double y = rect.y + rect.height + 0.5;
      set_color(cr, palette.divider, 0.75);
      cairo_move_to(cr, rect.x, y);
      cairo_line_to(cr, rect.x + rect.width, y);
      cairo_stroke(cr);
    }
  }
  for (const auto &cell : frame.layout.cells) {
    const bool selected = static_cast<int>(cell.candidate_index) == frame.selected;
    const auto &rect = cell.rect;
    if (selected && rect.width > 3 && rect.height > 3) {
      set_color(cr, palette.selected);
      rounded(cr, rect.x + 1.5, rect.y + 1.5, rect.width - 3, rect.height - 3, 5);
      cairo_fill_preserve(cr);
      set_color(cr, palette.selected_outline);
      cairo_stroke(cr);
    }
    if (cell.label) {
      const int label_width = std::min(20, cell.text_rect.x - rect.x - 4);
      grid::Rect label{rect.x + 3, rect.y, label_width, rect.height};
      const bool keycap = label.width >= 12 && label.height >= 18;
      if (keycap) {
        label.height = std::min(rect.height - 4, std::max(16, frame.font_pixels));
        label.y += (rect.height - label.height) / 2;
        set_color(cr, selected ? palette.text : palette.divider);
        rounded(cr, label.x + 0.5, label.y + 0.5, label.width - 1, label.height - 1, 3);
        if (selected) cairo_fill(cr);
        else cairo_stroke(cr);
      }
      draw_text(cr, std::string(1, cell.label), label, frame.font_pixels - 5, false,
                selected && keycap ? palette.selected_label : palette.muted,
                keycap ? PANGO_ALIGN_CENTER : PANGO_ALIGN_LEFT);
    }
    if (cell.candidate_index < frame.candidates.size())
      draw_text(cr, frame.candidates[cell.candidate_index], cell.text_rect,
                frame.font_pixels, cell.elide, palette.text);
  }
  if (!frame.expanded && !frame.layout.cells.empty() && frame.width >= 28) {
    const double divider_x = frame.width - 29.0;
    cairo_save(cr);
    set_color(cr, palette.divider);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, divider_x, 6.0);
    cairo_line_to(cr, divider_x, std::max(6.0, frame.height - 6.0));
    cairo_stroke(cr);
    cairo_restore(cr);
    chevron(cr, frame.width - 14.0, frame.height / 2.0, 9.0,
            palette.muted, 1.0);
  }
  if (!frame.page_text.empty())
    draw_text(cr, frame.page_text, frame.footer_rect,
              frame.font_pixels - 4, true, palette.muted, PANGO_ALIGN_RIGHT);
  cairo_restore(cr);
}

std::optional<size_t> hit_test(const Frame &frame, int x, int y) {
  return grid::hit_test(frame.layout,
                        static_cast<int>(std::floor(x / frame.scale_factor)),
                        static_cast<int>(std::floor(y / frame.scale_factor)));
}

std::optional<size_t> select_label(const Frame &frame, char label) {
  return grid::select_label(frame.layout, label);
}

} // namespace tipe::painter
