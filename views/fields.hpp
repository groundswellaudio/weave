#pragma once

#include "views_core.hpp"
#include "../util/tuple.hpp"

#include <cmath> // std::pow
#include <cstdlib> // strtod
#include <format>

namespace weave::widgets {

static constexpr vec2f min_size_field = {50, 15};

struct text_field : widget_base {
  
  using Self = text_field;
  
  widget_action<std::string_view> write;
  
  static constexpr float margin = 5;  
  
  struct style_t { 
    rgba_u8 background_color = colors::black;
    rgba_u8 edit_background_color = rgb_f(colors::cyan) * 0.3;
    rgba_u8 selection_color = rgba_u8(colors::cyan).with_alpha(0.3 * 255);
    rgba_u8 text_color = colors::white;
    rgba_u8 background_text_color = colors::gray;
  };
  
  style_t style;
  
  private : 
  
  std::string value_str;
  std::string background_text_str;
  glyph_positions glyph_pos;
  float font_size = 11;
  float height = 0;
  float edit_x_offset = 0;
  int cursor_index[2] = {-1, 0}; // left-right, cursor_index[1] is the caret
  bool show_caret : 1 = false;
  bool editing : 1 = false;
  
  void update_glyph_pos(const graphics_context& gc) {
    gc.get_glyph_positions(glyph_pos, value_str, {5, size().y / 2}, font_size);
  }
  
  void set_caret_position_from(point pos)
  {
    if (value().size() == 0)
      return;
    // this set the right cursor
    cursor_index[1] = glyph_pos.index_from_pos(pos.x + glyph_pos.pos_from_index(edit_x_offset));
  }
  
  void set_selection_from(point pos)
  {
    if (value().size() == 0)
      return;
    
    auto idx = glyph_pos.index_from_pos(pos.x + glyph_pos.pos_from_index(edit_x_offset));
    
    if (idx > cursor_index[0])
      cursor_index[1] = idx;
    else
      cursor_index[0] = idx;
  }
  
  auto& caret()             { return cursor_index[1]; }
	const auto& caret() const { return cursor_index[1]; }
	
	bool has_selection() const { return cursor_index[0] != -1; }
	
  public : 
  
  text_field(widget_id id) : widget_base{id} {}
  
  void enter_editing(event_context& ec) { 
    editing = true;
    show_caret = true;
    ec.grab_keyboard_focus(id());
    ec.animate(*this, [] (auto& self, ignore) { 
      self.show_caret = !self.show_caret;
      return self.editing; 
    }, 800);
    cursor_index[1] = value().size();
    cursor_index[0] = -1;
  }
  
  void exit_editing(event_context& ec) {
    editing = false;
    show_caret = false;
    edit_x_offset = 0;
    cursor_index[0] = -1;
    ec.request_repaint();
    ec.deanimate(id());
  }
  
  void set_font_size(float new_size, const graphics_context& ctx) {
    font_size = new_size;
    height = ctx.text_height(font_size);
    update_glyph_pos(ctx);
  }
  
  bool is_being_edited() const { return editing; }
  
  void set_value(std::string new_value, const graphics_context& gc) {
    value_str = WEAVE_MOVE(new_value); 
    cursor_index[1] = value_str.size();
    update_glyph_pos(gc);
  }
  
  void set_background_text(std::string_view str) {
    background_text_str = str;
  }
  
  const std::string& background_text() const {
    return background_text_str;
  }
  
  const std::string& value() const { return value_str; }
  
  void on_keyboard_focus_release(event_context& ec) {
    exit_editing(ec);
  }
  
  void on(mouse_event e, event_context& Ec) { 
    if (e.is_down()) {
      if (!editing) {
        enter_editing(Ec);
        set_caret_position_from(e.position);
      }
      else {
        cursor_index[0] = -1;
        set_caret_position_from(e.position);
        Ec.request_repaint();
      }
    }
    else if (e.is_drag() && editing) {
      set_selection_from(e.position);
      // dragging to the left/right : offset the text
      if (e.position.x > size().x) {
        unsigned old_offset = edit_x_offset;
        edit_x_offset += 0.2;
        edit_x_offset = std::min(edit_x_offset, (float)value().size());
        auto l = glyph_pos.pos_from_index(edit_x_offset);
        auto r = glyph_pos.max();
        if (r - l < size().x)
          edit_x_offset = old_offset;
      }
      else if (e.position.x < 0) {
        unsigned old_offset = edit_x_offset;
        edit_x_offset -= 0.2;
        edit_x_offset = std::max(edit_x_offset, 0.f);
      }
      Ec.request_repaint();
    }
  }
  
  widget_size_info size_info() const {
    widget_size_info res;
    res.min = point{50, height + 4};
    res.nominal = point{100, height + 4};
    res.max.y = height + 4;
    res.flex_factor = point{1, 0};
    return res;
  }
  
  void on_backspace(event_context& ec) {
    if (caret() == 0)
      return;
    if (has_selection())
    {
      value_str.erase(value_str.begin() + cursor_index[0], value_str.begin() + cursor_index[1]);
      cursor_index[1] = cursor_index[0];
      cursor_index[0] = -1;
    }
    else
    {
      value_str.erase( value_str.begin() + caret() - 1 );
      --caret();
    }
    update_glyph_pos(ec.graphics_context());
    try_decrease_x_offset();
    ec.request_repaint();
  }
  
  void on(keyboard_event e, event_context& Ec) {
    if (e.is_up())
      return;
    
    if (e.is_text_input()) {
      if (has_selection()) // replace selection with input
      {
        value_str.replace( value_str.begin() + cursor_index[0], value_str.begin() + cursor_index[1],
                           e.text_input().begin(), e.text_input().end() );
        cursor_index[1] = cursor_index[0] + 1;
        cursor_index[0] = -1;
      }
      else // insert after caret
      {
        auto input = e.text_input();
        value_str.insert( value_str.begin() + caret(), input.begin(), input.end() );
        caret() += input.size();
      }
      try_increase_x_offset();
      Ec.request_repaint();
      update_glyph_pos(Ec.graphics_context());
      return;
    }
    
    switch(e.key()) {
      case keycode::backspace: 
        on_backspace(Ec);
        return;
      case keycode::enter: 
        exit_editing(Ec);
        write(Ec, value_str);
        break;
      case keycode::arrow_left:
        if (has_selection()) {
          cursor_index[1] = cursor_index[0];
          cursor_index[0] = -1;
        }
        else {
          if (caret() == 0)
            return;
          --caret();
          if (caret() == edit_x_offset)
            edit_x_offset = edit_x_offset ? edit_x_offset - 1 : 0;
        }
        Ec.request_repaint();
        break;
      case keycode::arrow_right:
        if (has_selection())
          cursor_index[0] = -1;
        else {
          if (caret() == value_str.size())
            return;
          ++caret();
          try_increase_x_offset();
        }
        Ec.request_repaint();
        break;
      default: 
        break;
    }
  }
  
  void paint(painter& p) {
    p.fill_style(editing ? style.edit_background_color : style.background_color);
    p.fill(rectangle(size()));
    p.fill_style(style.text_color);
    p.stroke_style(colors::white);
    p.stroke(rounded_rectangle(size(), 3));
    
    p.font_size(font_size);
    p.text_align(text_align::x::left, text_align::y::center);
    
    auto pos = point{margin, size().y / 2};
    if (value().size() == 0) {
      p.fill_style(style.background_text_color);
      p.text(pos, background_text());
    }
    else {
      if (!editing)
        p.text(pos, value());
      else
      {
        auto str = std::string_view{value().begin() + edit_x_offset, value().end()};
        p.text(pos, str);
      }
    }
    
    if (editing && has_selection()) {
      auto cursor_pos_l = glyph_pos.pos_from_index(cursor_index[0]);
      auto cursor_pos_r = glyph_pos.pos_from_index(cursor_index[1]);
      rectangle r { {cursor_pos_l, 0}, {cursor_pos_r - cursor_pos_l, size().y} };
      p.fill_style(style.selection_color);
      p.fill(r);
    }
    
    if (show_caret) {
      auto px = glyph_pos.pos_from_index(caret()) - glyph_pos.pos_from_index(edit_x_offset) + margin;
      p.line( point{px, 0}, point{px, size().y}, 2 );
    }
  }
  
  private : 
  
  void try_increase_x_offset() {
    auto r = glyph_pos.pos_from_index(caret());
    auto l = glyph_pos.pos_from_index(edit_x_offset);
    while (r - l >= size().x - margin) {
      ++edit_x_offset;
      l = glyph_pos.pos_from_index(edit_x_offset);
    }
  }
  
  void try_decrease_x_offset() {
    if (caret() != edit_x_offset || edit_x_offset == 0)
      return;
    auto r = glyph_pos.pos_from_index(caret());
    auto l = r;
    while (l - r < size().x - margin && edit_x_offset != 0) {
      --edit_x_offset;
      l = glyph_pos.pos_from_index(edit_x_offset);
    }
  }
};

} // widgets

namespace weave::views {

template <class Setter>
struct text_field : view<text_field<Setter>>, view_modifiers {
  
  text_field(Setter fn) : setter{WEAVE_MOVE(fn)} {}
  
  text_field(std::string_view value, Setter fn) : value{value}, setter{WEAVE_MOVE(fn)} {}
  
  using widget_t = widgets::text_field;
  
  template <class S>
  auto build(const build_context& ctx, S& state) {
    auto res = widget_t{ctx.new_id()};
    res.set_background_text(background_text);
    if (value)
      res.set_value(std::string{*value}, ctx.graphics_context());
    res.set_font_size(font_size_v, ctx.graphics_context());
    res.write = [fn = setter] (event_context& ec, std::string_view str) {
      context_invoke<S>(fn, ec, str);
    };
    res.style = ctx.style_for<widget_t>();
    return res;
  }
  
  rebuild_result rebuild(text_field<Setter>& old, widget_ref elem, const build_context& ctx, auto& state) {
    auto& w = elem.as<widget_t>();
    w.style = ctx.style_for<widget_t>();
    if (!ctx.application_context().has_keyboard_focus(elem) && value && w.value() != *value) {
      w.set_value(std::string{*value}, ctx.graphics_context());
    }
    if (w.background_text() != background_text)
      w.set_background_text(background_text);
    if (old.font_size_v != font_size_v) {
      w.set_font_size(font_size_v, ctx.graphics_context());
      return rebuild_result::size_change;
    }
    return {};
  }
  
  auto&& set_value(this auto&& self, std::string_view str) {
    self.value = str;
    return self;
  }
  
  auto&& set_background_text(this auto&& self, std::string_view str) {
    self.background_text = str;
    return self;
  }
  
  auto&& font_size(this auto&& self, float new_size) {
    self.font_size_v = new_size;
    return self;
  }
  
  optional<std::string_view> value;
  std::string_view background_text;
  Setter setter;
  float font_size_v = 11;
};

} // views

struct numeric_field_properties {
  double min = 0, max = std::numeric_limits<double>::max();
};

namespace weave::widgets {

struct numeric_field : widget_base {
  
  using Self = numeric_field;
  
  numeric_field_properties prop;
  double value;
  std::string value_str;
  bool accept_decimal;
  widget_action<double> write;
  
  void on(mouse_event e, event_context& Ec) {
    if (e.is_double_click()) 
      Ec.grab_keyboard_focus(id());
  }
  
  widget_size_info size_info() const {
    widget_size_info res;
    res.min = min_size_field;
    res.nominal = point{100, 15};
    res.max.y = 15;
    res.flex_factor = point{1, 0};
    return res;
  }
  
  void update_from_str() {
    auto from_str = strtod(value_str.data(), nullptr);
    value = std::clamp(from_str, prop.min, prop.max);
    if (value != from_str)
      update_str();
  }
  
  void update_str() {
    value_str = std::format("{}", value);
  }
  
  void on(keyboard_event e, event_context& Ec) {
    if (e.is_up())
      return;
    
    if (is_number(e.key())) {
      value_str.push_back( to_character(e.key()) );
      Ec.request_repaint();
      return;
    }
    
    if (to_character(e.key()) == '.' && accept_decimal)
    {
      if (value_str.find('.') == std::string::npos) {
        value_str.push_back('.');
        Ec.request_repaint();
      }
      return;
    }
    
    switch(e.key()) {
      case keycode::backspace:
        value_str.pop_back();
        Ec.request_repaint();
        break;
      case keycode::enter: 
        update_from_str();
        Ec.release_keyboard_focus();
        write(Ec, value);
        break;
      
      default: 
        break;
    }
  }
  
  void paint(painter& p) {
    p.fill_style(colors::black);
    p.fill(area());
    p.stroke_style(colors::white);
    p.stroke(rounded_rectangle(size()));
    p.fill_style(colors::white);
    p.text_align(text_align::x::center, text_align::y::center);
    p.text(size() / 2, value_str);
  }
};

} // widgets

namespace weave::views {

template <class Lens>
struct numeric_field : view<numeric_field<Lens>> {
  
  using widget_t = widgets::numeric_field;
  
  numeric_field(auto lens) : lens{make_lens(lens)} {}
  
  template <class S>
  auto build(const build_context& ctx, S& state) {
    auto init_val = lens.read(state);
    auto res = widget_t{{ctx.new_id()}, prop, (double)init_val};
    res.update_str();
    res.set_size({50, 15});
    res.accept_decimal = std::is_floating_point_v<decltype(init_val)>;
    res.write = [a = lens] (event_context& ec, double value) {
      ec.request_rebuild();
      a.write(ec.state<S>(), value);
    };
    return res;
  }
  
  rebuild_result rebuild(numeric_field<Lens>& old, widget_ref elem, const build_context& ctx, auto& state) {
    auto& w = elem.as<widget_t>();
    auto val = lens.read(state);
    if (!ctx.application_context().has_keyboard_focus(elem))
    {
      w.value = val;
      w.update_str();
    }
    return {};
  }
  
  auto& range(double min, double max) {
    prop.min = min;
    prop.max = max;
    return *this;
  }

  Lens lens;
  numeric_field_properties prop;
};

template <class Lens>
numeric_field(Lens) -> numeric_field<make_lens_result<Lens>>;

} // views

namespace weave::widgets {

struct numeric_dial : widget_base 
{
  using prop_t = numeric_field_properties;
  
  numeric_dial(widget_id id, prop_t prop) : widget_base{id}, prop{prop} {}
  
  numeric_field_properties prop;
  float mult_mod;
  float value;
  write_fn<float> write;
  
  widget_size_info size_info() const {
    widget_size_info res;
    res.min = min_size_field;
    res.nominal = point{75, 15};
    res.max.y = 15;
    res.flex_factor = point{1, 0};
    return res;
  }
  
  void on(mouse_event e, event_context& ec) {
    if (e.is_down())
      mult_mod = (1.f - 3 * e.position.x / size().x);
    else if (e.is_drag())
    {
      auto delta = - std::pow(10, mult_mod) * e.drag_delta().y;
      auto NewVal = std::clamp<float>( value + delta, prop.min, prop.max );
      write(ec, NewVal);
      value = NewVal;
    }
  }
  
  void paint(painter& p) {
    p.stroke_style(colors::white);
    p.stroke(rounded_rectangle(size()));
    p.font_size(13.f);
    p.fill_style(colors::white);
    auto str = std::format("{:.2f}", value);
    p.text_align(text_align::x::center, text_align::y::center);
    p.text( sz / 2, str );
  }
  
  auto layout() const { return vec2f{50, 30}; }
};

} // widgets

namespace weave::views {

template <class L>
struct numeric_dial : simple_view_for<widgets::numeric_dial, L, numeric_field_properties> {
  
  numeric_dial(L lens, numeric_field_properties prop = {}) 
    : simple_view_for<widgets::numeric_dial, L, numeric_field_properties>{lens, prop} {} 
    
  auto& range(double min, double max) {
    this->min = min; 
    this->max = max;
    return *this;
  }
};

} // viwes