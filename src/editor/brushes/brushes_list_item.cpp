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

#include "editor/brushes/brushes_list_item.hpp"

#include "editor/brushes/brushes_name_edit_textbox.hpp"
#include "editor/editor.hpp"
#include "editor/editor_event_handling.hpp"
#include "editor/toolbox_widget.hpp"
#include "editor/object_menu.hpp"
#include "gui/menu_manager.hpp"
#include "math/rectf.hpp"
#include "math/vector.hpp"
#include "supertux/resources.hpp"
#include "video/color.hpp"
#include "video/drawing_context.hpp"

using EditorMode = Editor::EditorMode;

BrushesListItem::BrushesListItem(EditorToolboxWidget* parent, EditorBrush* brush) :
  MenuListItem(brush->get_name(), {}),
  m_parent(parent),
  m_brush(brush),
  m_brush_name_textbox(std::make_unique<BrushesNameEditTextbox>(this)),
  m_show_brush_name_textbox(),
  m_show_brush_name_tooltip(),
  m_current_brush_name()
{
  auto on_brush_selected = [&brush, this]
  {
    *(Editor::current()->get_tile_selection()) = *(brush);
  };
  auto brush_item = std::make_unique<MenuListItem>(brush->get_name(), on_brush_selected);

  auto is_brush_selected = [&brush, this]
  {
    return *(Editor::current()->get_tile_selection()) == *(brush);
  };
  brush_item->set_is_selected_handler(is_brush_selected);

  brush_item->set_draw_selected_indicator(false);
}

bool
BrushesListItem::has_focus() const
{
  return m_show_brush_name_textbox && m_brush_name_textbox->has_focus();
}

bool
BrushesListItem::event(const SDL_Event &ev)
{
  if (m_show_brush_name_textbox)
  {
    return m_brush_name_textbox->event(ev);
  }
  return false;
}

bool
BrushesListItem::on_mouse_button_up(const SDL_MouseButtonEvent &button)
{
  if (m_show_brush_name_textbox)
  {
    return m_brush_name_textbox->on_mouse_button_up(button);
  }

  return MenuListItem::on_mouse_button_up(button);
}

void
BrushesListItem::update(float dt_sec)
{
  MenuListItem::update(dt_sec);

  if (m_show_brush_name_textbox)
  {
    m_brush_name_textbox->update(dt_sec);

    if (!m_brush_name_textbox->has_focus())
    {
      m_show_brush_name_textbox = false;
    }
  }
}

Rectf
BrushesListItem::get_textbox_rect() const
{
  return { get_rect().p1() + Vector(2.f, 2.f),
           get_rect().p2() - Vector(2.f, 2.f) };
}

bool 
BrushesListItem::on_mouse_button_down(const SDL_MouseButtonEvent& button)
{
  // m_dragging = true;

  auto editor = Editor::current();
  auto event_handling = editor->get_event_handling();
  
  if (m_show_brush_name_textbox)
  {
    return m_brush_name_textbox->on_mouse_button_down(button);
  }

  auto textbox_rect = get_textbox_rect();
  auto mouse_pos = event_handling->get_mouse_pos();

  if (textbox_rect.contains(mouse_pos) && button.clicks == 2)
  {
    m_show_brush_name_textbox = true;
    m_current_brush_name = m_brush->get_name();

    m_brush_name_textbox->set_rect(textbox_rect);
    m_brush_name_textbox->bind_string(&m_current_brush_name);
  }

  return MenuListItem::on_mouse_button_down(button);
}

bool
BrushesListItem::on_mouse_motion(const SDL_MouseMotionEvent& motion)
{
  if (m_show_brush_name_textbox)
  {
    return m_brush_name_textbox->on_mouse_motion(motion);
  }

  auto mouse_pos = Editor::current()->get_event_handling()->get_mouse_pos();

  m_show_brush_name_tooltip = get_textbox_rect().contains(mouse_pos);

  return MenuListItem::on_mouse_motion(motion);
}

void 
BrushesListItem::draw(DrawingContext& context)
{
  MenuListItem::draw(context);

  if (m_show_brush_name_textbox)
  {
    m_brush_name_textbox->draw(context);
  }
  else if (m_show_brush_name_tooltip)
  {
    draw_full_name_tooltip(context);
  }
}

void
BrushesListItem::draw_full_name_tooltip(DrawingContext& context)
{
  auto mouse_pos = Editor::current()->get_event_handling()->get_mouse_pos();

  if (!m_rect.contains(mouse_pos))
    return;

  auto font = Resources::editor_menu_font;
  auto brush_name = m_brush->get_name();
  auto text_height = font->get_text_height(brush_name);
  auto text_width = font->get_text_width(brush_name);
  auto position = mouse_pos + Vector(35, 25);
  auto tooltip_rect = Rectf(position, position + Vector(text_width, text_height)).grown(2.f);

  context.color().draw_filled_rect(tooltip_rect.grown(1.f), Color::WHITE, LAYER_GUI + 15);
  context.color().draw_filled_rect(tooltip_rect, Color(0.3, 0.3, 0.3), LAYER_GUI + 15);
  context.color().draw_text(font, brush_name, position, FontAlignment::ALIGN_LEFT, LAYER_GUI + 15);
}