#pragma once

#include "views_core.hpp"
#include <string_view>
#include "../cursor.hpp"

namespace weave::widgets {

struct scrollable_base {
  
  static constexpr float bar_width = 8.f;
  
  // requires from the widget : 
  // scroll_zone(), the rectangle of the scrollable area, 
  // scroll_size(), the total height of the content,
  // a float scroll_offset member, how far the content is scrolled, 
  // and displace_scroll(delta), which moves the content by delta and adds delta to scroll_offset.
  // scroll_offset is the only scroll state: the scrollbar position is computed from it, 
  // so the two can't get out of sync when the zone or the content size change.
  
  // The scrollbar is only shown, and can only be grabbed, when the content doesn't fit
  bool has_scrollbar(this auto& self) {
    return self.scroll_size() > self.scroll_zone().size.y;
  }
  
  float max_scroll(this auto& self, float zone_height) {
    return std::max(0.f, self.scroll_size() - zone_height);
  }
  
  rectangle scrollbar_rect(this auto& self) {
    auto zone = self.scroll_zone();
    float h = zone.size.y;
    float content = self.scroll_size();
    float bar_h = content > h ? h * h / content : h;
    float max = self.max_scroll(h);
    float bar_pos = max > 0 ? self.scroll_offset / max * (h - bar_h) : 0.f;
    return {{self.size().x - bar_width, zone.origin.y + bar_pos}, {bar_width, bar_h}};
  }
  
  // Scrolls the content by delta, staying within [0, max_scroll]. Returns true if it moved
  bool scroll_by(this auto& self, float delta) {
    float target = std::clamp(self.scroll_offset + delta, 0.f, 
                              self.max_scroll(self.scroll_zone().size.y));
    if (target == self.scroll_offset)
      return false;
    self.displace_scroll(target - self.scroll_offset);
    return true;
  }
  
  // bar_delta is a displacement of the scrollbar: the bar travels (zone - bar height) 
  // while the content travels max_scroll
  void scrollbar_move(this auto& self, float bar_delta, event_context& ec) {
    float h = self.scroll_zone().size.y;
    float travel = h - self.scrollbar_rect().size.y;
    if (travel <= 0)
      return;
    if (self.scroll_by(bar_delta * self.max_scroll(h) / travel))
      ec.request_repaint();
  }
  
  // Call at the end of layout, with the height the scroll zone will have: brings 
  // scroll_offset back within range when the content or the zone changed size
  void clamp_scroll(this auto& self, float zone_height) {
    float target = std::clamp(self.scroll_offset, 0.f, self.max_scroll(zone_height));
    if (target != self.scroll_offset)
      self.displace_scroll(target - self.scroll_offset);
  }
  
  bool on(this auto& self, mouse_event e, event_context& ec) {
    if (e.is_scroll()) 
      return (self.scrollbar_move(-e.scroll_delta().y, ec), true);
    else if (e.is_drag() && self.is_dragging) 
      return (self.scrollbar_move(e.drag_delta().y, ec), true);
    else if (self.has_scrollbar() && self.scrollbar_rect().contains(e.position) && e.is_down())
      return (self.is_dragging = true, true);
    self.is_dragging = false;
    return false;
  }
  
  void on_child_event(this auto& self, mouse_event e, widget_ref, event_context& ec) {
    if (e.is_scroll())
      self.scrollbar_move(-e.scroll_delta().y, ec);
  }
  
  void paint(this auto& self, painter& p) {
    if (!self.has_scrollbar())
      return;
    p.fill_style(colors::gray);
    p.fill(rounded_rectangle(self.scrollbar_rect()));
  }
  
  void reset_scrollbar(this auto& self) {
    if (self.scroll_offset != 0)
      self.displace_scroll(-self.scroll_offset);
  }
  
  private : 
  
  bool is_dragging = false;
};

template <class T>
struct scrollable : widget_base, scrollable_base {
  
  rectangle scroll_zone() const {
    return {{0, 0}, size()};
  }
  
  float scroll_size() const {
    return child.size().y;
  }
  
  auto traverse_children(auto fn) {
    return fn(child);
  }
  
  auto layout(point sz) {
    if constexpr (requires {child.layout(sz);})
      child.layout(sz);
    clamp_scroll(sz.y);
    return size();
  }
  
  void displace_scroll(float delta) {
    child.set_position(child.position() - point{0, delta});
    scroll_offset += delta;
  }
  
  float scroll_offset = 0;
  T child; 
};

} // widgets

namespace weave::views {

template <class View>
struct scrollable : view<scrollable<View>> {
  
  using widget_t = widgets::scrollable<typename View::widget_t>;
  
  scrollable(point sz, View child) : size{sz}, child{child} {}
  
  template <class State>
  auto build(build_context b, State& state) {
    return widget_t{ {b.new_id(), size}, {}, child.build(b, state) };
  }
  
  template <class State>
  void rebuild(scrollable<View>& New, widget_ref w, build_context up, State& s) {
    child.rebuild(New.child, widget_ref{&w.as<widget_t>().child}, up, s);
  }
  
  vec2f size;
  View child;
};

template <class V>
scrollable(vec2f sz, V view) -> scrollable<V>;

} // views