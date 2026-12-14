//  SuperTux
//  Copyright (C) 2026 Tobias Markus <tobbi.bugs@googlemail.com>
//
//  This program is free software: you can redistribute it and/or modify
//  it under the terms of the GNU General Public License as published by
//  the Free Software Foundation, either version 3 of the License, or
//  (at your option) any later version.
//
//  This program is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program.  If not, see <http://www.gnu.org/licenses/>.

#pragma once

#include "editor/editor.hpp"
#include "editor/brushes/brushes_name_edit_textbox.hpp"
#include "editor/editor_event_handling.hpp"
#include "editor/tile_selection.hpp"
#include "editor/menu_list/menu_list_item.hpp"
#include "editor/menu_list/menu_list_separator.hpp"
#include "editor/widget.hpp"
#include "interface/control_textbox.hpp"
#include "math/rectf.hpp"

class EditorToolboxWidget;

class BrushesListItem : public MenuListItem
{
public:
  BrushesListItem(EditorToolboxWidget* parent, EditorBrush* brush);

  virtual bool has_focus() const override;

  virtual bool event(const SDL_Event &ev) override;

  virtual bool on_mouse_button_down(const SDL_MouseButtonEvent &button) override;

  virtual bool on_mouse_button_up(const SDL_MouseButtonEvent &button) override;
  virtual bool on_mouse_motion(const SDL_MouseMotionEvent &motion) override;

  virtual void update(float dt_sec) override;

  virtual void draw(DrawingContext& context) override;

  EditorBrush *get_editor_brush() const { return m_brush; }

public:
  void hide_textbox() { m_show_brush_name_textbox = false; }
  bool is_editing_brush_name() const { return m_show_brush_name_textbox; }

private:
  void draw_full_name_tooltip(DrawingContext &context);

  Rectf get_textbox_rect() const;

private:
  EditorToolboxWidget* m_parent;
  EditorBrush *m_brush;
  std::unique_ptr<BrushesNameEditTextbox> m_brush_name_textbox;
  bool m_show_brush_name_textbox;
  bool m_show_brush_name_tooltip;
  std::string m_current_brush_name;
};