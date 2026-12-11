#pragma once

#include "views_core.hpp"
#include "scrollable.hpp"
#include "modifiers.hpp"

#include <functional>
#include <ranges>

namespace weave {
  
  /// The trait used by the table view to determine how to present a type
  template <class T>
  struct table_model;
  
  namespace views {
    template <class T>
      requires complete_type<table_model<T>>
    struct table;
  } // views
  
} // weave

namespace weave::widgets {

struct table : widget_base, scrollable_base {
  
  friend struct scrollable_base;   // reads scroll_offset
  
  template <class T>  
    requires complete_type<table_model<T>>
  friend struct views::table;
  
  using selection_t = std::vector<unsigned>; 
  
  struct style_t {
    rgba_u8 background_color = rgb_f(colors::gray) * 0.3;
    rgba_u8 text_color = colors::white;
    rgba_u8 selection_color = rgba_u8(colors::cyan).with_alpha(70);
  };
  
  private : 
  
  static constexpr float first_row = 30;
  static constexpr float row_height = 15;
  
  struct cell {
  
    auto id() const {
      return index;
    }
    
    std::size_t index;
    std::vector<std::string> prop;
    bool selected = false;
  };
  
  struct property_col {
    std::string name;
    float pos;
    bool is_editable;
  };
  
  style_t style;
  unsigned first_selected;
  selection_t selection;
  std::vector<property_col> properties;
  std::vector<cell> cells_vec;
  std::optional<vec2i> focused_cell;
  std::optional<text_field> edited_field;
  int dragging = -1;
  float scroll_offset = 0;
  
  widget_action<vec2i, std::string_view> on_field_edit;
  widget_action<unsigned, std::size_t> cell_double_click;
  widget_action<popup_menu(selection_t)> popup;
  widget_action<const selection_t&> on_delete;
  // Which property we're currently using for sorting order, if any
  int property_sort_index : 31 = -1;
  // Whether the sorting order is increasing or decreasing
  bool property_sort_order : 1 = true;
  
  using Self = table;
  
  void set_properties(auto&& range) {
    auto it = std::ranges::begin(range);
    for (auto& p : properties)
     p.name = *it++;
    auto avg_width = size().x / std::ranges::size(range);
    auto pos_end = properties.size() 
      ? properties.back().pos + avg_width
      : 0.f;
    while (it != std::ranges::end(range))
    {
      properties.push_back(property_col{*it++, pos_end, true});
      pos_end += avg_width;
    }
  }
  
  public : 
  
  table(widget_id id, point size) : widget_base{id, size} {}
  
  auto size_info() const {
    widget_size_info res;
    res.min = point{100, first_row + row_height * 10};
    res.nominal = point{properties.size() * 30.f, first_row + row_height * 15};
    res.flex_factor = point{1, 1};
    return res;
  }
  
  template <class T>
    requires complete_type<table_model<T>>
  void set_cells(const T& data) {
    cells_vec.clear();
    int k = 0;
    for (auto&& [index, e] : table_model<T>{}.cells(data)) {
      cells_vec.push_back({static_cast<std::size_t>(index)});
      for (auto& p : table_model<T>{}.cell_properties(e))
        cells_vec.back().prop.push_back(p);
    }
    set_properties(table_model<T>{}.properties(data));
    for (unsigned k = 0; k < properties.size(); ++k) 
      properties[k].is_editable = table_model<T>{}.property_is_editable(k);
    // fewer rows can mean less to scroll
    clamp_scroll(scroll_zone().size.y);
  }
  
  const auto& cells() const {
    return cells_vec;
  }
  
  void sort_by_property(int property_index, bool less = true) {
    std::stable_sort( cells_vec.begin(), cells_vec.end(), [property_index, less] (auto& a, auto& b) {
      return less ? a.prop[property_index] < b.prop[property_index]
                  : a.prop[property_index] > b.prop[property_index];
    });
    property_sort_index = property_index;
    property_sort_order = less;
  }
  
  std::optional<vec2i> find_cell_at(point pos) const {
    int selected_row = (scroll_offset + pos.y - first_row) / row_height;
    if (selected_row >= cells_vec.size())
      return {};
    int k = 0;
    auto it  = properties.begin();
    ++it;
    for (;it != properties.end(); ++it)
    {
      if (it->pos > pos.x)
        return vec2i{k, selected_row};
      ++k;
    }
    return vec2i{k, selected_row};
  }
  
  void on(mouse_event e, event_context& Ec) 
  {
    if (e.is_down() && edited_field) {
      edited_field->unmount(Ec.tree());
      edited_field.reset();
      Ec.request_repaint();
    }
    
    if (scrollable_base::on(e, Ec))
      return;
    
    if (e.is_down()) {
      if (e.position.y < first_row) 
        handle_mouse_down_header(e.position);
      else 
        handle_mouse_down_body(e, Ec);
      Ec.request_repaint();
      return;
    }
    
    if (e.is_drag() && dragging != -1) {
      constexpr float margin = 50;
      int k = dragging;
      auto& posx = properties[k].pos;
      posx = e.position.x;
      float min = properties[k - 1].pos + margin;
      auto col_end = k == properties.size() - 1 ? size().x : properties[k + 1].pos;
      if (posx < min)
        posx = min;
      else {
        auto max = col_end - margin;
        posx = std::min(max, posx);
      }
      if (edited_field) { 
        auto p = edited_field->position();
        if (focused_cell->x == dragging) {
          edited_field->set_position({posx, p.y});
          auto w = col_end - properties[dragging].pos;
          edited_field->set_size({w, edited_field->size().y});
        }
        else if (focused_cell->x + 1 == dragging) {
          auto w = properties[dragging].pos - properties[focused_cell->x].pos; 
          edited_field->set_size( {w, edited_field->size().y} );
        }
      }
      Ec.request_repaint();
      return;
    }
    
    if (e.is_up())
      dragging = -1;
  }
  
  void on(keyboard_event e, event_context& ec) {
    if (e.is_down() && e.key() == keycode::backspace) {
      on_delete(ec, selection);
    }
  }
  
  bool traverse_children(auto&& fn) {
    return edited_field ? fn(*edited_field) : true;
  }
  
  static constexpr float margin = 5;
  
  void paint(painter& p) {
    // background
    auto background_col = style.background_color; // rgb_f(colors::gray) * 0.3;
    p.fill_style(background_col);
    p.fill(rectangle(size())); // background
    // outline
    p.stroke_style(rgba_f(colors::black).with_alpha(0.5));
    p.stroke(rectangle(size()));
    
    paint_header(p);
    
    {
      auto _ = p.translate({0, first_row});
      auto _ = p.scissor({0, 0}, scroll_zone().size);
      paint_body(p, size() - point{0, first_row});
    }
    
    scrollable_base::paint(p);
  }
  
  // Those are public because scrollable needs to see them 
  
  // keeps the scroll offset within range when the table is resized
  void layout(point sz) {
    clamp_scroll(sz.y - first_row);
  }
  
  float scroll_size() const {
    return cells().size() * row_height;
  }
  
  rectangle scroll_zone() const {
    return {{0, first_row}, {size().x, size().y - first_row}};
  }
  
  void displace_scroll(float delta) {
    scroll_offset += delta;
    scroll_offset = std::max(scroll_offset, 0.f);
    if (edited_field)
      edited_field->set_position(edited_field->position() - point{0, delta});
  }
  
  private : 
  
  void handle_mouse_down_body(mouse_event e, event_context& Ec) {
    if (e.is_right_click() && popup) {
      auto w = popup(Ec, selection);
      w.set_position(e.position + absolute_position(Ec.tree()));
      enter_popup_menu(Ec, std::move(w));
      return;
    }
    auto cell = find_cell_at(e.position);
    if (!cell)
      return;
    Ec.grab_keyboard_focus(id());
    auto [col, row] = *cell;
    if (e.is_double_click() && cell_double_click) {
      cell_double_click(Ec, row, cells_vec[row].index);
      return;
    }
    bool select_range = Ec.is_held(key_modifier::shift);
    if (select_range && selection.size()) {
      auto i = selection.front();
      for (auto& c : cells_vec)
        c.selected = false;
      selection.erase(selection.begin() + 1, selection.end());
      auto di = row <= first_selected ? 1 : -1;
      for (int idx = row; idx != first_selected; idx += di) {
        selection.push_back(cells_vec[idx].index);
        cells_vec[idx].selected = true;
      }
      cells_vec[first_selected].selected = true;
    }
    else {
      if (focused_cell == cell && properties[col].is_editable) {
        // Clicking on a single item again : edit the field
        enter_edit_field(col, row, Ec);
      }
      else {
        for (auto& c : cells_vec)
          c.selected = false;
        selection.clear();
        selection.push_back(cells_vec[row].index);
        cells_vec[row].selected = true;
        first_selected = row;
      }
      focused_cell = *cell;
    }
  }
  
  void enter_edit_field(int col, int row, event_context& Ec) {
    auto field_width = (col == properties.size() - 1) 
      ? size().x - properties[col].pos
      : properties[col + 1].pos - properties[col].pos;
    point field_size {field_width, row_height};
    edited_field.emplace(Ec.tree().new_id());
    edited_field->set_size(field_size);
    edited_field->set_position( {properties[col].pos, first_row + row * row_height - scroll_offset} );
    edited_field->enter_editing(Ec);
    edited_field->set_value(cells_vec[row].prop[col], Ec.graphics_context());
    edited_field->write = [this, col, row] (event_context& Ec, auto&& str) { 
      cells_vec[row].prop[col] = str;
      if (on_field_edit)
        on_field_edit(Ec, {col, row}, str);
      edited_field->unmount(Ec.tree());
      edited_field.reset();
    };
    edited_field->style.background_color = style.background_color;
    Ec.tree().insert(*edited_field, id());
    Ec.grab_mouse_focus(edited_field->id());
    Ec.grab_keyboard_focus(edited_field->id());
  }
  
  void handle_mouse_down_header(point p) {
    auto sort_by = [this] (int prop_index) {
      bool increasing = true;
        // Swap the order if we're clicking on the same property
      if (prop_index == property_sort_index)
        increasing = !property_sort_order;
      sort_by_property(prop_index, increasing);
    };
    
    for (unsigned k = 1; k < properties.size(); ++k) 
    {
      auto& [_, posx, _] = properties[k];
      float x = p.x;
      if (x < posx - 5) {
        sort_by(k - 1);
        return;
      }
      if (std::abs(x - posx) < 10)
      {
        dragging = k; 
        return;
      }
    }
    // if we reach here, we have a click on the last tab
    sort_by(properties.size() - 1);
  }
  
  void paint_header(painter& p) {
    p.font_size(13);
    p.fill_style(style.text_color);
    float pos_x = 0;
    p.stroke_style(colors::black);
    
    auto _ = p.scissor({0, 0}, size());
    
    p.text_align(text_align::x::left, text_align::y::center);
    
    for (auto& [prop, posx, _] : properties) {
      if (posx > size().x)
        break;
      p.line( {posx, 0}, {posx, first_row}, 1 );
      p.text( {5 + posx, first_row / 2}, prop );
    }
    
    // Property order indicator
    if (property_sort_index != -1) {
      auto right_x = 
        property_sort_index == (properties.size() - 1) 
              ? size().x 
              : properties[property_sort_index + 1].pos;
      
      auto tri_sz = 4; 
      auto tri = triangle(circle({right_x - tri_sz * 2, first_row / 2}, tri_sz), 
                          degrees{property_sort_order ? 90.f : -90.f});
      p.fill(tri);
    }
  }
  
  void paint_body(painter& p, point body_sz) {
    p.fill_style(style.text_color);
    int cells_begin = scroll_offset / row_height;
    int cells_end = (scroll_offset + scroll_zone().size.y) / row_height + 1;
    cells_end = std::min(cells_end, (int) cells_vec.size());
    
    float pos = (int) -scroll_offset % (int) row_height;
    
    assert( cells_begin >= 0 );
    
    for (int i = cells_begin; i < cells_end; ++i, pos += row_height) {
      auto& c = cells_vec[i];
      int k = 0;
      for (auto& prop : c.prop) {
        auto left_x = properties[k].pos;
        
        float width = k == c.prop.size() - 1 
          ? (size().x - left_x) 
          : properties[k + 1].pos - left_x;
        
        p.fill_style(style.text_color);
        p.text_bounded({margin + properties[k++].pos, pos + row_height / 2}, width - margin * 2, prop);
        
        if (c.selected)
        {
          p.fill_style(style.selection_color);
          p.fill(rectangle{point{0, pos}, point{size().x, row_height}});  
        }
        
        if (left_x + width >= size().x)
          break;
      }
    }
  }
};

} // widgets

namespace weave::views {

template <class T>
  requires complete_type<table_model<T>>
struct table : view<table<T>>, view_modifiers {
  
  table(const observed_value<T>& data) : data{data} {}
  
  using widget_t = widgets::table;
  using model_t = table_model<std::decay_t<T>>;
  
  auto build(const build_context& ctx, auto& state) {
    widget_t res {ctx.new_id(), {400, 400}};
    res.style = ctx.style_for<widget_t>();
    res.set_properties(model_t{}.properties(data.get()));
    res.set_cells(data.get());
    res.cell_double_click = cell_double_click;
    res.popup = popup_opener;
    res.on_delete = delete_action;
    
    version = data.version();
    return res;
  }
  
  rebuild_result rebuild(const table<T>& old, widget_ref w, const build_context& ctx, auto& state) {
    auto& wb = w.as<widget_t>();
    wb.style = ctx.style_for<widget_t>();
    version = old.version;
    if (&data != &old.data || version != data.version()) {
      version = data.version();
      wb.set_properties(model_t{}.properties(data.get()));
      wb.set_cells(data.get());
    }
    wb.cell_double_click = cell_double_click;
    wb.popup = popup_opener;
    wb.on_delete = delete_action;
    return {};
  }
  
  template <class S, class RT, class... Args>
  auto& on_cell_double_click(member_fn_ptr<RT, S, Args...> fn) {
    cell_double_click = [fn] (event_context& ec, std::size_t cell_id) {
      context_invoke<S>(fn, ec, cell_id);
    };
    return *this;
  }
  
  template <class S, class RT, class... Args>
    requires (!std::is_same_v<S, event_context&>)
  auto& on_cell_double_click(ptr<RT(S, Args...)> fn) {
    cell_double_click = [fn] (event_context& ec, std::size_t cell_id) {
      context_invoke<S>(fn, ec, cell_id);
    };
    return *this;
  }
  
  auto& on_cell_double_click(ptr<void(event_context&, unsigned, std::size_t)> fn) {
    cell_double_click = [fn] (event_context& ec, unsigned cell_index, std::size_t cell_id) {
      ec.request_rebuild();
      ec.request_repaint();
      std::invoke(fn, ec, cell_index, cell_id);
    };
    return *this;
  }
  
  template <class S>
  auto& on_cell_double_click(auto&& fn) {
    cell_double_click = [fn] (event_context& ec, std::size_t cell_id) {
      context_invoke<S>(fn, ec, cell_id);
    };
    return *this;
  }
  
  template <class S>
  auto& on_delete(auto&& fn) {
    delete_action = [fn] (event_context& ec, widgets::table::selection_t selected) {
      context_invoke<S>(fn, ec, selected);
    };
    return *this;
  } 
  
  auto& popup_menu(auto fn) {
    popup_opener = fn;
    return *this;
  }
  
  const observed_value<T>& data;
  widget_action<unsigned, std::size_t> cell_double_click;
  widget_action<widgets::table::selection_t> delete_action;
  widget_action<widgets::popup_menu(widgets::table::selection_t)> popup_opener;
  unsigned version;
};

template <class T>
table(T&) -> table<T&>;

template <class T>
table(T&&) -> table<T>;

} // views