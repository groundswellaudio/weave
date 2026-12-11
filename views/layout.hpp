#pragma once

#include "views_core.hpp"
#include "scrollable.hpp"
#include "modifiers.hpp"
#include "../util/tuple.hpp"
#include "../util/util.hpp"

#include <span>
#include <algorithm>
#include <concepts>
#include <vector>

namespace weave {

struct stack_data {
  float interspace = 8;
  point margin {0, 0};
  float align_ratio = 0;
  rgba_u8 background_color {0, 0, 0, 0};
  bool fill_cross_axis = false;
};

template <class... Ts>
struct stack 
{
  template <class Fn>
  void traverse(Fn fn) {
    apply([fn] (auto&&... args) {
      (fn(args), ...);
    }, children);
  }
  
  auto&& interspace(this auto&& self, float val) {
    self.info.interspace = val;
    return self;
  }
  
  auto&& margin(this auto&& self, vec2f margin) {
    self.info.margin = margin;
    return WEAVE_FWD(self);
  }
  
  auto&& align(this auto&& self, float ratio) {
    self.info.align_ratio = ratio;
    return WEAVE_FWD(self);
  }
  
  auto&& align_center(this auto&& self) {
    self.info.align_ratio = 0.5;
    return WEAVE_FWD(self);
  }
  
  auto&& background_color(this auto&& self, rgba_u8 col) {
    self.info.background_color = col;
    return WEAVE_FWD(self);
  }
  
  auto&& fill_cross_axis(this auto&& self) {
    self.info.fill_cross_axis = true;
    return WEAVE_FWD(self);
  }
  
  tuple<Ts...> children;
  stack_data info;
};

namespace impl {
  
  // Called after the sizing has been done
  // If slot_sizes is not empty, the i-th element gets a slot of slot_sizes[i] along the axis
  // (used by grid to keep the columns aligned), and slot_align positions it inside its slot.
  // Otherwise each element takes exactly its own size along the axis.
  void place_stack_layout_elements(std::span<widget_box> children, 
                                   std::vector<point>& sizes, stack_data data, int axis,
                                   point this_size, 
                                   std::span<const float> slot_sizes = {},
                                   float slot_align = 0)
  {
    float axis_pos = data.margin[axis];
    auto it = sizes.begin();
    std::size_t i = 0;
    
    for (auto& c : children)
    {
      c.set_size(*it++);
      float slot = slot_sizes.empty() ? c.size()[axis] : slot_sizes[i];
      point pos;
      pos[axis] = axis_pos + slot_align * (slot - c.size()[axis]);
      pos[!axis] = data.margin[!axis] + data.align_ratio * 
                                (this_size[!axis] - c.size()[!axis] - 2 * data.margin[!axis]);
      c.set_position(pos);
      
      axis_pos += slot;
      axis_pos += data.interspace;
      ++i;
    }
    
    axis_pos -= data.interspace;
    axis_pos += data.margin[axis];
    
    //assert( axis_pos == this_size[axis] && "incoherent final size in stack layout" );
  }
  
  // Works on `sizes`, the sizes being computed: the children still have their sizes
  // from the previous layout, which can be completely different (e.g. after a resize)
  void resolve_max_constraints(std::span<widget_box> children, 
                               std::vector<point>& sizes,
                               const std::vector<widget_size_info>& sz_infos, int axis, 
                               point this_size,
                               stack_data data)
  {
    float occupied_axis = 2 * data.margin[axis];
    for (auto& sz : sizes)
      occupied_axis += sz[axis];
    if (!sizes.empty())
      occupied_axis += data.interspace * (sizes.size() - 1);
    
    float remaining_space = this_size[axis] - occupied_axis;
    
    // aspect_ratio is width / height
    auto cross_from_axis = [axis] (float sz_axis, float ratio) {
      return axis == 0 ? sz_axis / ratio : sz_axis * ratio;
    };
    auto axis_from_cross = [axis] (float sz_cross, float ratio) {
      return axis == 0 ? sz_cross * ratio : sz_cross / ratio;
    };
    
    for (int k = 0; k < 3; ++k)
    {
      std::vector<int> unconstrained_idx;
      
      for (auto i : iota(children.size())) 
      {
        auto& szi = sz_infos[i];
        auto sz = sizes[i];
        auto sz_axis = sz[axis];
        auto sz_max_axis = szi.max[axis];
        if (sz_axis >= sz_max_axis) {
          remaining_space += (sz_axis - sz_max_axis);
          sizes[i][axis] = sz_max_axis;
        }
        // If we arrive at a conflict with the aspect ratio, modify first the cross axis size to fit, then the axis size if needed
        else if (szi.aspect_ratio 
                 && std::abs(cross_from_axis(sz[axis], *szi.aspect_ratio) - sz[1 - axis]) > 1e-3f) 
        {
          auto old_sz_axis = sz_axis; 
          auto cross_limit = std::min(szi.max[1 - axis], this_size[1 - axis] - 2 * data.margin[1 - axis]);
          sz[1 - axis] = cross_from_axis(sz[axis], *szi.aspect_ratio);
          if (sz[1 - axis] > cross_limit) {
            sz[1 - axis] = cross_limit;
            sz[axis] = axis_from_cross(sz[1 - axis], *szi.aspect_ratio);
          }
          else if (sz[1 - axis] < szi.min[1 - axis]) {
            sz[1 - axis] = szi.min[1 - axis];
            sz[axis] = axis_from_cross(sz[1 - axis], *szi.aspect_ratio);
          }
          sizes[i] = sz;
          remaining_space += old_sz_axis - sz[axis]; 
        }
        else if (!szi.aspect_ratio)
          unconstrained_idx.push_back(i);
      }
      
      if (std::abs(remaining_space) < 1e-3 || !unconstrained_idx.size())
        return;
      
      float sum_unconstrained_flex = 0;
      
      for (auto i : unconstrained_idx)
        sum_unconstrained_flex += sz_infos[i].flex_factor[axis];
      
      // None of the remaining widget are flexible, nothing to do
      if (sum_unconstrained_flex == 0)
        return;
      
      for (auto i : unconstrained_idx) {
        auto& szi = sz_infos[i];
        auto& sz_axis = sizes[i][axis];
        sz_axis += remaining_space * szi.flex_factor[axis] / sum_unconstrained_flex;
        sz_axis = std::max(szi.min[axis], std::min(szi.max[axis], sz_axis));
      }
      
      remaining_space = 0;
    }
  }
  
  // Share of the space to remove that each element gives up, like CSS flex-shrink: 
  // proportional to flex * nominal. Falls back to flex alone when every nominal is 0. 
  // Returns all zeros if none of the elements can shrink.
  inline std::vector<float> shrink_shares(const std::vector<widget_size_info>& sz_infos, 
                                          std::span<const int> idx, int axis)
  {
    std::vector<float> res(idx.size(), 0.f);
    float sum_weighted = 0, sum_flex = 0;
    for (auto i : idx) {
      sum_weighted += sz_infos[i].flex_factor[axis] * sz_infos[i].nominal[axis];
      sum_flex += sz_infos[i].flex_factor[axis];
    }
    for (std::size_t k = 0; k < idx.size(); ++k) {
      auto& szi = sz_infos[idx[k]];
      if (sum_weighted > 0)
        res[k] = szi.flex_factor[axis] * szi.nominal[axis] / sum_weighted;
      else if (sum_flex > 0)
        res[k] = szi.flex_factor[axis] / sum_flex;
    }
    return res;
  }
  
  void resolve_min_constraints(std::span<widget_box> children, 
                               std::vector<point>& sizes,
                               const std::vector<widget_size_info>& sz_infos, int axis, 
                               point this_size)
  {
    while (true)
    {
      float space_to_remove = 0;
      
      std::vector<int> shrinkable_idx;
      
      for (auto i : iota(children.size())) 
      {
        auto sz_min_axis = sz_infos[i].min[axis];
        if (sizes[i][axis] < sz_min_axis) {
          space_to_remove += (sz_min_axis - sizes[i][axis]);
          sizes[i][axis] = sz_min_axis;
        }
        else if (sizes[i][axis] > sz_min_axis && sz_infos[i].flex_factor[axis] > 0)
          shrinkable_idx.push_back(i);
      }
      
      // Nothing left to shrink: the children overflow the stack
      if (space_to_remove == 0 || shrinkable_idx.empty())
        return;
      
      auto shares = shrink_shares(sz_infos, shrinkable_idx, axis);
      for (std::size_t k = 0; k < shrinkable_idx.size(); ++k)
        sizes[shrinkable_idx[k]][axis] -= space_to_remove * shares[k];
    }
  }
  
  void stack_layout(std::span<widget_box> children, stack_data data, int axis, 
                    point this_size)
  { 
    // set_size potentially call layout, so first we compute the sizes in this vector before setting them
    std::vector<point> sizes;
    std::vector<widget_size_info> sz_infos;
    
    for (auto& c : children)
      sz_infos.push_back(c.size_info());
    
    sizes.resize(children.size());
    
    float sum_nominal = 0;
    for (auto szi : sz_infos)
      sum_nominal += szi.nominal[axis];
    
    sum_nominal += data.interspace * (children.size() - 1);
    sum_nominal += data.margin[axis] * 2;
    
    auto size_from_axis = [&] (int i, float sz_axis) -> point {
      auto szi = sz_infos[i];
      auto cross_axis_size =  
        szi.aspect_ratio ? (axis == 0 ? sz_axis / *szi.aspect_ratio 
                                      : sz_axis * *szi.aspect_ratio)
                         :
             szi.flex_factor[1 - axis] != 0 
               ? (this_size[1 - axis] - 2 * data.margin[1 - axis])
               : szi.nominal[1 - axis];
      
      // If we arrive at a conflict with the maximum and aspect ratio, adjust axis size 
      if (szi.aspect_ratio 
          && (cross_axis_size > this_size[1 - axis] - data.margin[1 - axis] * 2
          || cross_axis_size > szi.max[1 - axis]))
      {
        cross_axis_size = std::min(this_size[1 - axis] - data.margin[1 - axis] * 2, szi.max[1 - axis]);
        sz_axis = axis ? cross_axis_size * *szi.aspect_ratio : cross_axis_size / *szi.aspect_ratio;
      }
      
      point res;
      res[axis] = sz_axis;
      res[1 - axis] = cross_axis_size;
      return res;
    };
    
    auto sum_flex = 0.f; 
    
    for (auto szi : sz_infos)
      sum_flex += szi.flex_factor[axis];
    
    if (sum_nominal < this_size[axis]) 
    {
      auto remaining_space = this_size[axis] - sum_nominal;
      
      if (sum_flex != 0.f)
      {
        for (auto i : iota(children.size())) 
        {
          auto axis_sz = sz_infos[i].nominal[axis] 
                            + remaining_space * sz_infos[i].flex_factor[axis] / sum_flex;
          point sz = size_from_axis(i, axis_sz);
          sizes[i] = sz;
        }
      }
      else 
      {
        // None of the children are extensible, just set them to nominal size
        for (auto i : iota(children.size())) {
          point sz = size_from_axis(i, sz_infos[i].nominal[axis]);
          sizes[i] = sz;
        }
      }
      
      resolve_max_constraints(children, sizes, sz_infos, axis, this_size, data);
    }
    else 
    {
      // sum_nominal includes the margins and interspaces, so it can't be used to 
      // normalize the shares: shrink_shares only weights the children themselves
      auto space_to_remove = sum_nominal - this_size[axis];
      
      std::vector<int> all_idx;
      for (auto i : iota(children.size()))
        all_idx.push_back(i);
      auto shares = shrink_shares(sz_infos, all_idx, axis);
      
      // Only the axis size first: it can go below the min (even negative) here, 
      // resolve_min_constraints clamps it and gives the difference back to the others
      for (auto i : iota(children.size()))
        sizes[i][axis] = sz_infos[i].nominal[axis] - space_to_remove * shares[i];
      
      resolve_min_constraints(children, sizes, sz_infos, axis, this_size);
      
      // Then the cross axis, from the final axis size
      for (auto i : iota(children.size()))
        sizes[i] = size_from_axis(i, sizes[i][axis]);
    }
    
    for (auto [c, sz] : std::ranges::views::zip(children, sizes))
      c.set_size(sz);
    
    place_stack_layout_elements(children, sizes, data, axis, this_size);
  }
  
  struct stack_updater : view_sequence_updater<stack_updater> {
    build_context b;
    std::vector<widget_box>& vec;
    std::vector<widget_box> graveyard;
    int& index;
    widget_id this_id;
    bool mutated = false;
    
    [[no_unique_address]] non_copyable _;
    
    void consume(auto&& W) {
      auto box = widget_box{WEAVE_FWD(W)};
      auto it = vec.insert(vec.begin() + index++, std::move(box));
      it->mount(b.widget_tree(), this_id);
      mutated = true;
    }
    
    widget_ref next() {
      return vec[index++].borrow();
    }
    
    widget_ref destroy() {
      graveyard.push_back(WEAVE_MOVE(vec[index++]));
      mutated = true;
      return graveyard.back().borrow();
    }
  };

  template <class T, class V, class S>
  auto build_stack(V& view, const build_context& ctx, S& state, auto&&... ctor_args) {
    T Res { {ctx.new_id()}, WEAVE_FWD(ctor_args)... };
    auto consumer = [&] (auto&& elem) {
      Res.children_vec.push_back( widget_box{WEAVE_FWD(elem)} );
      Res.children_vec.back().mount(ctx.widget_tree(), Res.id());
    };
    
    tuple_for_each([&] (auto& elem) {
      elem.seq_build(consumer, ctx, state);
    }, view.children);
    
    return Res;
  }
  
  template <class T, class V, class S>
  rebuild_result rebuild_stack(V& New, auto& Old, widget_ref wb, const build_context& ctx, S& state) {
    auto& w = wb.as<T>();
    
    int index = 0;
    stack_updater seq_updater {
      {}, 
      ctx, 
      w.children_vec,
      {}, 
      index, 
      wb.id()
    };
    
    rebuild_result res;
    
    tuple_for_each_with_index( [&] (auto elem_index, auto& elem)
    { 
      res |= elem.seq_rebuild(get<elem_index.value>(Old.children), seq_updater, ctx, state);
    }, New.children);
    
    std::erase_if(w.children_vec, [] (const widget_box& b) { return !b; });
    
    // If some underlying items were deleted or added, reset the scrollbar position
    if (seq_updater.mutated)
      w.reset_scrollbar();
    
    if (seq_updater.mutated || (res & rebuild_result::size_change)) {
      w.layout(w.size());
      return {};
    }
    
    return res;
  }
  
  // A column or a row of a grid
  struct grid_track {
    float min = 0;
    float nominal = 0;
    float max = 0;
    float flex = 0;
  };
  
  // Size of each track so that together they fill `available` when their constraints allow it
  inline std::vector<float> distribute_grid_tracks(const std::vector<grid_track>& tracks, 
                                                   float available)
  {
    std::vector<float> sizes;
    for (auto& t : tracks)
      sizes.push_back(std::max(t.nominal, t.min));
    
    auto total = [&] { 
      float res = 0;
      for (auto s : sizes)
        res += s;
      return res;
    };
    
    float delta = available - total();
    
    if (delta > 0) 
    {
      // Grow the flexible tracks, proportionally to their flex factor, up to their max.
      // A track reaching its max gives its share back to the others on the next pass.
      for (std::size_t pass = 0; pass < tracks.size() && delta > 1e-3f; ++pass) 
      {
        float sum_flex = 0;
        for (auto i : iota(tracks.size()))
          if (tracks[i].flex > 0 && sizes[i] < tracks[i].max)
            sum_flex += tracks[i].flex;
        
        if (sum_flex == 0)
          break;
        
        for (auto i : iota(tracks.size()))
          if (tracks[i].flex > 0 && sizes[i] < tracks[i].max)
            sizes[i] = std::min(tracks[i].max, sizes[i] + delta * tracks[i].flex / sum_flex);
        
        delta = available - total();
      }
    }
    else if (delta < 0) 
    {
      // Shrink every track towards its min, proportionally to the room it has left
      float room = 0;
      for (auto i : iota(tracks.size()))
        room += std::max(0.f, sizes[i] - tracks[i].min);
      
      if (room > 0) {
        float to_remove = std::min(-delta, room);
        for (auto i : iota(tracks.size())) {
          float r = std::max(0.f, sizes[i] - tracks[i].min);
          sizes[i] -= to_remove * r / room;
        }
      }
    }
    
    return sizes;
  }
  
  // Size of an element placed in a cell of the grid
  inline point grid_cell_size(const widget_size_info& szi, point cell) 
  {
    point res;
    for (int axis : {0, 1}) {
      float v = szi.flex_factor[axis] > 0 ? cell[axis] 
                                          : std::min(szi.nominal[axis], cell[axis]);
      res[axis] = std::max(szi.min[axis], std::min(szi.max[axis], v));
    }
    
    // Keep the aspect ratio, as large as possible inside the cell
    if (szi.aspect_ratio) {
      res.x = cell.x;
      res.y = res.x / *szi.aspect_ratio;
      if (res.y > cell.y) {
        res.y = cell.y;
        res.x = res.y * *szi.aspect_ratio;
      }
    }
    
    return res;
  }
  
} // impl

namespace widgets {

template <int Axis>
struct stack : widget_base, scrollable_base
{
  stack_data data;
  std::vector<widget_box> children_vec;
  
  float scroll_offset = 0, total_height = 0;
  // if scrollable
  optional<float> min_scroll_axis;
  
  stack(widget_id id, stack_data d) : widget_base{id}, data{d} {}
  
  rectangle scroll_zone() const {
    return {{0, 0}, size()};
  }
  
  float scroll_size() const {
    return total_height; 
  }
  
  void displace_scroll(float delta) {
    for (auto& c : children_vec) {
      auto p = c.position();
      p[Axis] -= delta;
      c.set_position(p);
    }
    scroll_offset += delta;
  }
  
  void on(mouse_event e, event_context& ec) {
    if (min_scroll_axis)
      scrollable_base::on(e, ec);
  }
  
  void on_child_event(mouse_event e, widget_ref r, event_context& ec) {
    if (min_scroll_axis)
      scrollable_base::on_child_event(e, r, ec);
  }
  
  void paint(painter& p) {
    p.fill_style(data.background_color);
    p.fill(rectangle(size()));
    if (min_scroll_axis)
      scrollable_base::paint(p);
    // p.stroke_style(colors::green);
    //  p.stroke(rectangle(size()));
  }
  
  auto size_info() const {
    widget_size_info res;
    
    res.flex_factor = point{0, 0};
    
    if (!children_vec.size()) {
      return res;
    }
    
    for (auto& e : children_vec) {
      auto i = e.size_info();
      res.min[Axis] += i.min[Axis];
      res.min[1 - Axis] = std::max(res.min[1 - Axis], i.min[1 - Axis]);
      res.max[Axis] += i.max[Axis];
      res.max[1 - Axis] = std::max(res.max[1 - Axis], i.max[1 - Axis]);
      res.nominal[Axis] += i.nominal[Axis];
      
      res.flex_factor += i.flex_factor;
      
      res.nominal[1 - Axis] = std::max(res.nominal[1 - Axis], 
                                       i.nominal[1 - Axis]);
    }
    
    res.min[Axis] += (children_vec.size() - 1) * data.interspace;
    res.max[Axis] += (children_vec.size() - 1) * data.interspace;
    res.min += data.margin * 2.f;
    res.max += data.margin * 2.f;
    res.nominal[Axis] += data.margin[Axis] * 2.f + (children_vec.size() - 1) * data.interspace;
    res.nominal[1 - Axis] += data.margin[1 - Axis] * 2.f;
    // Average the flex factor cross axis
    res.flex_factor[1 - Axis] /= children_vec.size();
    
    if (min_scroll_axis) {
      res.min[Axis] = *min_scroll_axis;
      res.flex_factor[Axis] = 1;
      res.min[1 - Axis] += scrollable_base::bar_width;
      res.nominal[1 - Axis] += scrollable_base::bar_width;
      res.max[1 - Axis] += scrollable_base::bar_width;
    }
    
    return res;
  }
  
  bool traverse_children(auto&& fn) {
    return std::all_of(children_vec.begin(), children_vec.end(), fn);
  }
  
  void layout(point sz) {
    if (min_scroll_axis)
      sz[1 - Axis] -= scrollable_base::bar_width;
    impl::stack_layout(children_vec, data, Axis, sz);
    if (children_vec.size()) {
      auto& w = children_vec.back();
      // include the margin after the last element, so that it can be scrolled into view
      total_height = w.position()[Axis] + w.size()[Axis] + data.margin[Axis];
    }
    if (min_scroll_axis)
    {
      for (auto& c : children_vec) {
        auto p = c.position();
        p[Axis] -= scroll_offset;
        c.set_position(p);
      }
      // sz is the size this stack is getting: size() is still the old one here
      clamp_scroll(sz.y);
    }
  }
};

using hstack = stack<0>;
using vstack = stack<1>;

struct flow : widget_base, scrollable_base {
  
  flow(widget_id id) : widget_base{id} {}
  
  rectangle scroll_zone() const {
    return {{0, 0}, size()};
  }
  
  float scroll_size() const {
    return total_height;
  }
  
  void displace_scroll(float delta) {
    for (auto& c : children_vec)
      c.set_position(c.position() - point{0, delta});
    scroll_offset += delta;
  }
  
  auto size_info() const {
    widget_size_info res;
    res.min = nominal_size / 2; 
    res.nominal = nominal_size;
    res.flex_factor = flex_factor;
    return res;
  }
  
  void layout(point sz) 
  {
    if (!children_vec.size()) {
      total_height = 0;
      clamp_scroll(sz.y);
      return;
    }
    
    auto row_begin = children_vec.begin();
    auto row_end = children_vec.begin();
    float p = margin.x;
    float y = margin.y;
    
    float row_height = 0;
    
    while (true) {
      auto i = row_end->size_info();
      auto next = p;
      next += interspace.x;
      next += i.nominal.x;
      // a row must be at least as high as the min height of its elements
      row_height = std::max({i.nominal.y, i.min.y, row_height});
      
      auto do_row_layout = [&] () {
        stack_data stack_prop;
        stack_prop.interspace = interspace.x;
        stack_prop.margin = margin;
        stack_prop.margin.y = 0;
        impl::stack_layout(std::span{row_begin, row_end}, stack_prop, 0, point{sz.x, row_height});
        for (auto ic = row_begin; ic != row_end; ++ic) 
          ic->set_position(ic->position() + point{0, y - scroll_offset});
      };
      
      if (i.aspect_ratio) 
        row_height = std::max(i.nominal.x / *i.aspect_ratio, row_height);
      
      // an element wider than the flow still gets a row of its own, 
      // otherwise this loop would never advance
      if (next + margin.x > sz.x && row_end != row_begin) {
        do_row_layout();
        p = margin.x;
        row_begin = row_end;
        y += row_height + interspace.y;
        row_height = 0;
      }
      else {
        p = next;
        ++row_end;
        if (row_end == children_vec.end()) {
          do_row_layout();
          total_height = y + row_height + margin.y;
          // sz is the size this flow is getting: size() is still the old one here
          clamp_scroll(sz.y);
          return;
        }
      }
    }
  }
  
  auto traverse_children(auto&& fn) {
    return std::all_of(children_vec.begin(), children_vec.end(), fn);
  }
  
  void paint(painter& p) {
    p.fill_style(background_color);
    p.fill(rounded_rectangle(size(), rounded_radius));
    scrollable_base::paint(p);
  }
  
  void on(mouse_event e, event_context& ec) {
    scrollable_base::on(e, ec);
  }
  
  std::vector<widget_box> children_vec;
  point nominal_size = {300, 300};
  point interspace = {5, 5};
  point margin = {5, 5};
  point flex_factor = {1, 1};
  rgba_u8 background_color = colors::black;
  float rounded_radius = 0;
  float scroll_offset = 0;
  float total_height = 0;
};

// Elements are placed row by row, num_columns per row. Every element of a column 
// has the same slot width, every element of a row the same slot height.
struct grid : widget_base {
  
  grid(widget_id id) : widget_base{id} {}
  
  std::size_t columns() const {
    return std::min<std::size_t>(std::max(1, num_columns), children_vec.size());
  }
  
  std::size_t rows() const {
    auto cols = columns();
    return cols ? (children_vec.size() + cols - 1) / cols : 0;
  }
  
  // Constraints of the columns (axis 0) or of the rows (axis 1)
  std::vector<impl::grid_track> tracks(int axis, const std::vector<widget_size_info>& infos) const {
    auto cols = columns();
    std::vector<impl::grid_track> res(axis == 0 ? cols : rows());
    for (auto i : iota(infos.size())) {
      auto& t = res[axis == 0 ? i % cols : i / cols];
      auto& szi = infos[i];
      t.min     = std::max(t.min, szi.min[axis]);
      t.nominal = std::max(t.nominal, szi.nominal[axis]);
      t.max     = std::max(t.max, szi.max[axis]);
      t.flex    = std::max(t.flex, szi.flex_factor[axis]);
    }
    return res;
  }
  
  std::vector<widget_size_info> children_size_infos() const {
    std::vector<widget_size_info> res;
    res.reserve(children_vec.size());
    for (auto& c : children_vec)
      res.push_back(c.size_info());
    return res;
  }
  
  // Space taken by the margins and the interspaces along an axis
  float gaps(int axis, std::size_t num_tracks) const {
    return 2 * margin[axis] + interspace[axis] * (num_tracks > 0 ? num_tracks - 1 : 0);
  }
  
  widget_size_info size_info() const {
    widget_size_info res;
    res.flex_factor = point{0, 0};
    if (children_vec.empty())
      return res;
    
    auto infos = children_size_infos();
    for (int axis : {0, 1}) {
      auto ts = tracks(axis, infos);
      float g = gaps(axis, ts.size());
      res.min[axis] = res.nominal[axis] = res.max[axis] = g;
      for (auto& t : ts) {
        res.min[axis] += t.min;
        res.nominal[axis] += std::max(t.nominal, t.min);
        res.max[axis] += t.max;
        res.flex_factor[axis] = std::max(res.flex_factor[axis], t.flex);
      }
    }
    return res;
  }
  
  void layout(point sz) {
    if (children_vec.empty())
      return;
    
    auto infos = children_size_infos();
    auto cols = columns();
    auto col_tracks = tracks(0, infos);
    auto row_tracks = tracks(1, infos);
    auto col_w = impl::distribute_grid_tracks(col_tracks, sz.x - gaps(0, col_tracks.size()));
    auto row_h = impl::distribute_grid_tracks(row_tracks, sz.y - gaps(1, row_tracks.size()));
    
    // each row is laid out like an hstack whose slots are the column widths
    stack_data row_data;
    row_data.interspace = interspace.x;
    row_data.margin = point{margin.x, 0};
    row_data.align_ratio = align.y;
    
    float y = margin.y;
    for (auto r : iota(row_h.size())) {
      auto begin = r * cols;
      auto end = std::min(begin + cols, children_vec.size());
      
      std::vector<point> sizes;
      for (auto i = begin; i < end; ++i)
        sizes.push_back(impl::grid_cell_size(infos[i], point{col_w[i - begin], row_h[r]}));
      
      auto row = std::span{children_vec.begin() + begin, children_vec.begin() + end};
      impl::place_stack_layout_elements(row, sizes, row_data, 0, point{sz.x, row_h[r]}, 
                                        std::span<const float>{col_w}.first(end - begin), 
                                        align.x);
      for (auto& c : row)
        c.set_position(c.position() + point{0, y});
      
      y += row_h[r] + interspace.y;
    }
  }
  
  auto traverse_children(auto&& fn) {
    return std::all_of(children_vec.begin(), children_vec.end(), fn);
  }
  
  void reset_scrollbar() {}   // called by impl::rebuild_stack
  
  void paint(painter& p) {
    p.fill_style(background_color);
    p.fill(rectangle(size()));
  }
  
  void on(mouse_event, event_context&) {}
  
  std::vector<widget_box> children_vec;
  int num_columns = 1;
  point interspace = {5, 5};
  point margin = {0, 0};
  point align = {0, 0};   // position of an element smaller than its cell: 0 = left/top, 1 = right/bottom
  rgba_u8 background_color = {0, 0, 0, 0};
};

} // widgets

namespace views 
{

template <class T, class... Ts>
struct stack_base : view<stack_base<T, Ts...>>, stack<Ts...> {
  
  optional<float> min_scroll_sz;
  optional<rgba_u8> background_col;
  
  template <class... Vs>
  constexpr stack_base(Vs&&... ts) : stack<Ts...>{{WEAVE_FWD(ts)...}} {} 
  
  stack_base(stack_base&& o) = default;
  stack_base(const stack_base&) = default;
  
  template <class S>
  auto build(const build_context& ctx, S& state) 
  {
    auto Res = impl::build_stack<T>(*this, ctx, state, this->info);
    Res.min_scroll_axis = min_scroll_sz;
    if (background_col) {
      Res.data.background_color = *background_col;
    }
    return Res;
  }
  
  template <class S>
  rebuild_result rebuild(auto& Old, widget_ref wb, const build_context& ctx, S& state) {
    auto& wl = wb.as<T>();
    wl.min_scroll_axis = min_scroll_sz;
    if (background_col) {
      wl.data.background_color = *background_col;
    }
    return impl::rebuild_stack<T>(*this, Old, wb, ctx, state);
  }
  
  void destroy(widget_ref w, application_context& ctx) {
    auto& wb = w.as<T>();
    // erase this widget from the tree, don't erase the children recursively : 
    // they will be erased in the call to seq_destroy
    ctx.widget_tree().erase(wb.id());
    
    auto lift_destroy = [it = wb.children_vec.begin()] mutable {
      return (it++)->borrow();
    };
    tuple_for_each( [&] (auto& elem) {
      elem.seq_destroy(lift_destroy, ctx);
    }, this->children );
  }
  
  auto&& scrollable(this auto&& self, float min_scroll_size = 300) {
    self.min_scroll_sz = min_scroll_size;
    return self;
  }
  
  auto&& background(this auto&& self, rgba_u8 col) {
    self.background_col = col;
    return self;
  }
};

template <class... Ts>
  requires (is_view_sequence<Ts> && ...)
struct vstack : stack_base<widgets::stack<1>, Ts...>, view_modifiers
{ 
  using widget_t = widgets::stack<1>;
  template <class... Vs>
    requires (std::constructible_from<Ts, Vs&&> && ...)
  vstack(Vs&&... ts) : stack_base<widgets::vstack, Ts...>{(Vs&&)ts...} {}
  vstack(vstack&&) = default;
  vstack(const vstack&) = default;
  vstack& operator=(vstack&&) = default;
  vstack& operator=(const vstack&) = default;
};

template <class... Ts>
vstack(Ts...) -> vstack<Ts...>;

template <class... Ts>
  requires (is_view_sequence<Ts> && ...)
struct hstack : stack_base<widgets::stack<0>, Ts...>, view_modifiers
{ 
  using widget_t = widgets::stack<0>;
  template <class... Vs>
    requires (std::constructible_from<Ts, Vs&&> && ...)
  hstack(Vs&&... ts) : stack_base<widgets::hstack, Ts...>{(Vs&&)ts...} {}
  hstack(hstack&&) = default;
  hstack(const hstack&) = default;
  hstack& operator=(hstack&&) = default;
  hstack& operator=(const hstack&) = default;
};

template <class... Ts>
hstack(Ts...) -> hstack<Ts...>;

template <class... Ts>
struct flow : view<flow<Ts...>> {
  
  template <class... Vs>
    requires (std::constructible_from<Ts, Vs&&> && ...)
  flow(float width, Vs&&... ts) 
  : width{width}, children{WEAVE_FWD(ts)...} {}
  
  auto build(auto&& ctx, auto& state) {
    auto res = impl::build_stack<widgets::flow>(*this, ctx, state);
    res.rounded_radius = rounded_radius;
    return res;
  }
  
  auto rebuild(flow<Ts...>& Old, widget_ref w, auto&& ctx, auto& state) {
    auto& f = w.as<widgets::flow>();
    f.rounded_radius = rounded_radius;
    return impl::rebuild_stack<widgets::flow>(*this, Old, w, ctx, state);
  }
  
  void destroy(widget_ref r, application_context& ctx) {
    auto& wb = r.as<widgets::flow>();
    ctx.widget_tree().erase(wb.id());
    auto lift_destroy = [it = wb.children_vec.begin()] mutable {
      return (it++)->borrow();
    };
    
    tuple_for_each( [&] (auto& elem) {
      elem.seq_destroy(lift_destroy, ctx);
    }, children );
  }
  
  auto& rounded(float val) {
    rounded_radius = val;
    return *this;
  }
  
  float width;
  tuple<Ts...> children;
  float rounded_radius = 0;
};

template <class... Ts>
flow(float, Ts... ts) -> flow<Ts...>;  

// grid{3, a, b, c, d, e} : elements placed row by row, 3 per row
template <class... Ts>
struct grid : view<grid<Ts...>>, view_modifiers {
  
  using widget_t = widgets::grid;
  
  template <class... Vs>
    requires (std::constructible_from<Ts, Vs&&> && ...)
  grid(int num_columns, Vs&&... ts) 
  : num_columns{num_columns}, children{WEAVE_FWD(ts)...} {}
  
  void apply_properties(widgets::grid& g) const {
    g.num_columns = num_columns;
    g.interspace = interspace_v;
    g.margin = margin_v;
    g.align = align_v;
    g.background_color = background_color_v;
  }
  
  auto build(const build_context& ctx, auto& state) {
    auto res = impl::build_stack<widgets::grid>(*this, ctx, state);
    apply_properties(res);
    return res;
  }
  
  rebuild_result rebuild(grid<Ts...>& Old, widget_ref w, const build_context& ctx, auto& state) {
    auto& g = w.as<widgets::grid>();
    apply_properties(g);
    auto res = impl::rebuild_stack<widgets::grid>(*this, Old, w, ctx, state);
    if (num_columns != Old.num_columns || interspace_v != Old.interspace_v 
        || margin_v != Old.margin_v || align_v != Old.align_v) {
      // set_size only calls layout when the size changes, so lay out the new arrangement here
      g.layout(g.size());
      return rebuild_result::size_change;
    }
    return res;
  }
  
  void destroy(widget_ref r, application_context& ctx) {
    auto& wb = r.as<widgets::grid>();
    ctx.widget_tree().erase(wb.id());
    auto lift_destroy = [it = wb.children_vec.begin()] mutable {
      return (it++)->borrow();
    };
    tuple_for_each( [&] (auto& elem) {
      elem.seq_destroy(lift_destroy, ctx);
    }, children );
  }
  
  auto&& interspace(this auto&& self, point val) {
    self.interspace_v = val;
    return WEAVE_FWD(self);
  }
  
  auto&& margin(this auto&& self, point val) {
    self.margin_v = val;
    return WEAVE_FWD(self);
  }
  
  // Position of the elements smaller than their cell, from {0, 0} (top left) to {1, 1} (bottom right)
  auto&& align(this auto&& self, point ratio) {
    self.align_v = ratio;
    return WEAVE_FWD(self);
  }
  
  auto&& align_center(this auto&& self) {
    self.align_v = point{0.5, 0.5};
    return WEAVE_FWD(self);
  }
  
  auto&& background_color(this auto&& self, rgba_u8 col) {
    self.background_color_v = col;
    return WEAVE_FWD(self);
  }
  
  int num_columns;
  tuple<Ts...> children;
  point interspace_v = {5, 5};
  point margin_v = {0, 0};
  point align_v = {0, 0};
  rgba_u8 background_color_v = {0, 0, 0, 0};
};

template <class... Ts>
grid(int, Ts... ts) -> grid<Ts...>;

} // views

} // weave