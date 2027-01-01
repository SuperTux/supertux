//  SuperTux
//  Copyright (C) 2020 A. Semphris <semphris@protonmail.com>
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

#include "interface/control_button.hpp"

#include "math/vector.hpp"
#include "supertux/resources.hpp"
#include "video/video_system.hpp"
#include "video/viewport.hpp"

ControlButton::ControlButton(std::string label) :
  InterfaceControl(),
  m_btn_label(std::move(label)),
  m_background_color(get_widget_color()),
  m_mouse_down(false)
{
}

Color
ControlButton::get_background_color() const
{
  if (m_is_hovered || m_mouse_down || m_has_focus)
  {
    return get_widget_color();
  }

  return m_background_color;
}

void
ControlButton::set_background_color(const Color& color)
{
  m_background_color = color;
}

void
ControlButton::draw(DrawingContext& context)
{
  InterfaceControl::draw(context);

  context.color().draw_filled_rect(m_rect, get_background_color(), 2.f, LAYER_GUI);

  context.color().draw_text(Resources::small_font,
                            m_btn_label,
                            Vector((m_rect.get_left() + m_rect.get_right()) / 2,
                                   (m_rect.get_top() + m_rect.get_bottom()) / 2 - Resources::small_font->get_height() / 2),
                            FontAlignment::ALIGN_CENTER,
                            LAYER_GUI,
                            Color::WHITE);
}

bool
ControlButton::on_mouse_button_up(const SDL_MouseButtonEvent& button)
{
  if (button.button != SDL_BUTTON_LEFT)
    return false;

  Vector mouse_pos = VideoSystem::current()->get_viewport().to_logical(button.x, button.y);
  if (!m_rect.contains(mouse_pos) || !m_mouse_down) {
    m_mouse_down = false;
    return false;
  }

  m_mouse_down = false;

  call_on_activate_callbacks();

  set_has_focus(false);

  return true;
}

bool
ControlButton::on_mouse_button_down(const SDL_MouseButtonEvent& button)
{
  if (button.button == SDL_BUTTON_LEFT)
  {
    Vector mouse_pos = VideoSystem::current()->get_viewport().to_logical(button.x, button.y);
    if (!m_rect.contains(mouse_pos))
    {
      set_has_focus(false);
    }
    else
    {
      set_has_focus(true);
      m_mouse_down = true;
    }
  }
  return false;
}

bool
ControlButton::on_key_up(const SDL_KeyboardEvent& key)
{
  if (!m_has_focus)
    return false;

  if (key.key == SDLK_SPACE || key.key == SDLK_RETURN || key.key == SDLK_RETURN2) {
    call_on_activate_callbacks();
    m_mouse_down = false;
    return true;
  }

  return false;
}

bool
ControlButton::on_key_down(const SDL_KeyboardEvent& key)
{
  if (!m_has_focus)
    return false;

  if (key.key == SDLK_SPACE || key.key == SDLK_RETURN || key.key == SDLK_RETURN2) {
    m_mouse_down = true;
    return true;
  }

  return false;
}

void
ControlColorButton::draw(DrawingContext& context)
{
  ControlButton::draw(context);

  auto height = m_rect.get_height();
  auto offset = Vector(2, 2);
  auto target_rect = Rectf(m_rect.p1() + offset,
                           m_rect.p1() + Vector(height, height) - offset);
  context.color().draw_filled_rect(target_rect, get_color(), 2.f, LAYER_GUI);
}
