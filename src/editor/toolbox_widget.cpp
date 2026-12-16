//  SuperTux
//  Copyright (C) 2015 Hume2 <teratux.mail@gmail.com>
//                2024 Vankata453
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

#include "editor/toolbox_widget.hpp"

#include "editor/button_widget.hpp"
#include "editor/editor.hpp"
#include "editor/brushes/brushes_list_item.hpp"
#include "editor/menu_list/menu_list_item.hpp"
#include "editor/menu_list/menu_list_widget.hpp"
#include "editor/node_marker.hpp"
#include "editor/object_info.hpp"
#include "editor/toolbar_widget.hpp"
#include "editor/tilebox.hpp"
#include "editor/tip.hpp"
#include "editor/tool_icon.hpp"
#include "gui/menu_manager.hpp"
#include "gui/mousecursor.hpp"
#include "gui/menu.hpp"
#include "interface/control_enum.hpp"
#include "supertux/colorscheme.hpp"
#include "supertux/gameconfig.hpp"
#include "supertux/globals.hpp"
#include "supertux/level.hpp"
#include "supertux/resources.hpp"
#include "util/gettext.hpp"
#include "util/reader_collection.hpp"
#include "util/reader_document.hpp"
#include "util/reader_mapping.hpp"
#include "util/writer.hpp"
#include "video/drawing_context.hpp"
#include "video/video_system.hpp"
#include "video/viewport.hpp"

#include <physfs.h>

using EditorMode = Editor::EditorMode;
using InputMode = Editor::InputMode;
using ObjectMoveMode = Editor::ObjectMoveMode;

EditorToolboxWidget::EditorToolboxWidget(Editor& editor) :
  m_editor(editor),
  m_tilebox(new EditorTilebox(editor, Rectf())),
  m_pos_x(0.f),
  m_hovered_item(HoveredItem::NONE),
  m_hovered_tool(-1),
  m_rubber(new ToolIcon("images/engine/editor/rubber.png")),
  m_input_mode(new ToolIcon("images/engine/editor/select-mode0.png")),
  m_node_marker_mode(new ToolIcon("images/engine/editor/path_node.png")),
  m_move_mode(new ToolIcon("images/engine/editor/move-mode0.png")),
  m_tile_groups_dropdown(std::make_unique<ControlEnum<int>>()),
  m_object_groups_dropdown(std::make_unique<ControlEnum<int>>()),
  m_brushes(),
  m_brushes_list_widget(std::make_unique<MenuListWidget>()),
  m_has_mouse_focus(false)
{
  m_input_mode->push_mode("images/engine/editor/select-mode1.png");
  m_input_mode->push_mode("images/engine/editor/select-mode2.png");
  m_input_mode->push_mode("images/engine/editor/select-mode3.png");
  m_move_mode->push_mode("images/engine/editor/move-mode1.png");
  //settings_mode->push_mode("images/engine/editor/settings-mode1.png");

  m_rubber->push_mode("images/engine/editor/box-rubber.png");
  m_rubber->push_mode("images/engine/editor/fill-rubber.png");
  m_rubber->push_mode("images/engine/editor/same-tile-rubber.png");

  auto prepare_dropdowns = [this]()
  {
    prepare_tile_group_dropdown();
    prepare_object_group_dropdown();
  };

  auto editor_project = Editor::current()->get_project();
  editor_project->add_sector_set_callback(prepare_dropdowns);
  editor_project->add_tileset_reloaded_callback([this]
                                                { prepare_tile_group_dropdown(); });

  load_brushes_from_file();
  set_mouse_tool();
}

void
EditorToolboxWidget::set_mode(const EditorMode& editor_mode)
{
  if (editor_mode == EditorMode::OBJECT)
  {
    select_last_object_group();

    if (m_input_mode->get_mode() > 1)
    {
      m_input_mode->set_mode(0);
    }

    if (m_rubber->get_mode() > 1)
    {
      m_rubber->set_mode(0);
    }
  }
  else
  {
    select_last_tile_group();
  }
  
  update_mouse_icon();
}

void
EditorToolboxWidget::prepare_tile_group_dropdown()
{
  auto editor_project = Editor::current()->get_project();
  auto& tile_groups = editor_project->get_tile_groups();
  m_tile_groups_dropdown->clear_items();

  int i = 0;
  for (const auto &tile_group : tile_groups)
  {
    m_tile_groups_dropdown->add_option(i, tile_group.name);
    i++;
  }
  m_tile_groups_dropdown->bind_value(&(m_tilebox->m_tile_group_id));
  auto on_tile_group_select = [this]
  {
    select_tile_group(m_tilebox->m_tile_group_id);
  };
  m_tile_groups_dropdown->m_on_change_callbacks.emplace_back(on_tile_group_select);
  load_brushes_for_current_tilegroup();

  if (tile_groups.size() > 0)
  {
    select_tile_group(0);
  }
}

void
EditorToolboxWidget::prepare_object_group_dropdown()
{
  auto editor_project = Editor::current()->get_project();
  auto level = editor_project->get_level();
  bool is_worldmap = level->is_worldmap();
  auto& object_groups = get_tilebox().get_object_info().m_groups;

  m_object_groups_dropdown->clear_items();
  
  int i = 0;
  auto selected_object_group = -1;
  for (const auto &object_group : object_groups)
  {
    if (object_group.is_worldmap() == is_worldmap)
    {
      if (selected_object_group == -1)
      {
        selected_object_group = i;
      }
      m_object_groups_dropdown->add_option(i, object_group.get_name());
    }
    i++;
  }
  m_object_groups_dropdown->bind_value(&(m_tilebox->m_object_group_id));
  auto on_object_group_select = [this]
  {
    select_object_group(m_tilebox->m_object_group_id);
  };
  m_object_groups_dropdown->m_on_change_callbacks.emplace_back(on_object_group_select);

  if (selected_object_group > -1)
  {
    select_object_group(selected_object_group);
  }
}

void
EditorToolboxWidget::load_brushes_for_current_tilegroup()
{
  m_brushes_list_widget->clear_items();

  auto active_tilegroup_id = m_tilebox->get_active_tile_group()->id;

  for(const auto& brush : m_brushes)
  {
    auto tilegroup_id = brush->get_tilegroup_id();
    if (tilegroup_id > 0 && tilegroup_id != active_tilegroup_id)
      continue;

    auto brush_item = std::make_unique<BrushesListItem>(this, brush.get());
    m_brushes_list_widget->add_item(std::move(brush_item));
  }
  on_window_resize();
}

void
EditorToolboxWidget::load_brushes_from_file()
{
  m_brushes.clear();

  if (!PHYSFS_exists("editor_brushes"))
  {
    log_warning << "editor_brushes file could not be found. Skipping.";
    return;
  }

  auto brushes_document = ReaderDocument::from_file("editor_brushes");
  auto brushes_root = brushes_document.get_root();

  if (brushes_root.get_name() != "supertux-editor-brushes")
  {
    log_warning << "editor_brushes file is not a valid supertux editor brush definition" << std::endl;
    return;
  }

  auto brush_definitions = brushes_root.get_collection();
  for (const auto& brush : brush_definitions.get_objects())
  {
    auto brush_definition = brush.get_mapping();
    auto editor_brush = std::make_unique<EditorBrush>();

    brush_definition.get("name", editor_brush->m_name);
    brush_definition.get("tilegroup_id", editor_brush->m_tilegroup_id);
    brush_definition.get("width", editor_brush->m_width);
    brush_definition.get("height", editor_brush->m_height);
    brush_definition.get("tiles", editor_brush->m_tiles);

    m_brushes.push_back(std::move(editor_brush));
  }
}

void
EditorToolboxWidget::save_brushes_to_file()
{
  Writer brushes_writer("editor_brushes");
  brushes_writer.start_list("supertux-editor-brushes");
  for(const auto& brush : m_brushes)
  {
    brushes_writer.start_list("brush");
    brushes_writer.write("name", brush->get_name());
    brushes_writer.write("tilegroup_id", brush->get_tilegroup_id());
    brushes_writer.write("width", brush->m_width);
    brushes_writer.write("height", brush->m_height);
    brushes_writer.write("tiles", brush->m_tiles, brush->m_width);
    brushes_writer.end_list("brush");
  }
  brushes_writer.end_list("supertux-editor-brushes");
}

void
EditorToolboxWidget::draw(DrawingContext& context)
{
  draw_separator(context);

  if (m_editor.get_editor_mode() == EditorMode::TILE)
  {
    m_tile_groups_dropdown->draw(context);
    m_brushes_list_widget->draw(context);
  }
  else
  {
    m_object_groups_dropdown->draw(context);
    context.color().draw_filled_rect(m_brushes_list_widget->get_area(), g_config->editorcolor, LAYER_GUI);
  }

  m_tilebox->draw(context);

  context.color().set_blur(g_config->editor_blur);
  context.color().draw_filled_rect(Rectf(Vector(m_pos_x, 0.f),
                                         Vector(context.get_width(), 96.f)),
                                   g_config->editorcolor,
                                   0.0f, LAYER_GUI-10);
  context.color().set_blur(0);
}

void
EditorToolboxWidget::draw_separator(DrawingContext& context)
{
  constexpr float LINE_THICKNESS = 1.f;
  Rectf border_rect = Rectf{SCREEN_WIDTH - 128.f - LINE_THICKNESS, 0,
                            SCREEN_WIDTH - 128.f, static_cast<float>(SCREEN_HEIGHT - 32.f)};
  Color line_color = (g_config->editorcolor - Color(0.2, 0.2, 0.2, 0.2)).validate();
  context.color().draw_filled_rect(border_rect, line_color, LAYER_GUI + 1);

  Rectf shadow_rect = border_rect;
  shadow_rect.set_left(border_rect.get_left() - 16 + LINE_THICKNESS);
  shadow_rect.set_right(border_rect.get_right() - LINE_THICKNESS);

  auto start_color = Color(0.0f, 0.0f, 0.0f, 0.0f);
  auto end_color = Color(0.0f, 0.0f, 0.0f, 0.2f);
  context.color().draw_gradient(start_color, end_color, LAYER_GUI + 1,
                                GradientDirection::HORIZONTAL, shadow_rect);
}

bool
EditorToolboxWidget::on_mouse_button_up(const SDL_MouseButtonEvent& button)
{
  if (m_editor.get_editor_mode() == EditorMode::TILE &&
      m_tile_groups_dropdown->on_mouse_button_up(button))
  {
    return true;
  }
  
  if (m_editor.get_editor_mode() == EditorMode::OBJECT &&
      m_object_groups_dropdown->on_mouse_button_up(button))
  {
    return true;
  }

  if (m_editor.get_editor_mode() == EditorMode::TILE &&
      m_brushes_list_widget->on_mouse_button_up(button))
  {
    return true;
  }

  return m_tilebox->on_mouse_button_up(button);
}

bool
EditorToolboxWidget::on_mouse_button_down(const SDL_MouseButtonEvent& button)
{
  auto editor_mode = m_editor.get_editor_mode();
  if (editor_mode == EditorMode::TILE &&
      m_tile_groups_dropdown->on_mouse_button_down(button))
  {
    return true;
  }

  if (editor_mode == EditorMode::OBJECT &&
      m_object_groups_dropdown->on_mouse_button_down(button))
  {
    return true;
  }

  if (m_tilebox->on_mouse_button_down(button) ||
      (editor_mode == EditorMode::TILE && m_brushes_list_widget->on_mouse_button_down(button)))
  {
    if (editor_mode == EditorMode::TILE)
    {
      m_editor.get_overlay_widget()->update_autotileset();
    }
    update_mouse_icon();
    return true;
  }

  return false;
}

bool
EditorToolboxWidget::has_focus() const
{
  auto editor_mode = m_editor.get_editor_mode();
  if (editor_mode != EditorMode::TILE)
  {
    return false;
  }

  for (const auto &item : m_brushes_list_widget->get_menu_items())
  {
    if (item->has_focus())
      return true;
  }

  return false;
}

bool
EditorToolboxWidget::on_key_up(const SDL_KeyboardEvent &key)
{
  if (m_editor.get_editor_mode() == EditorMode::TILE &&
      m_brushes_list_widget->on_key_up(key))
  {
    return true;
  }
  return false;
}

bool EditorToolboxWidget::on_key_down(const SDL_KeyboardEvent& key)
{
  if (m_editor.get_editor_mode() == EditorMode::TILE &&
      m_brushes_list_widget->on_key_down(key))
  {
    return true;
  }
  return false;
}

void
EditorToolboxWidget::set_rubber_tool()
{
  m_editor.set_selected_object_class_name("");
  m_tilebox->get_tiles()->set_tile(0);
  m_editor.get_overlay_widget()->update_autotileset();

  if (m_editor.get_editor_mode() == EditorMode::TILE)
  {
    m_rubber->set_mode((int)m_editor.get_input_mode());
  }
  else
  {
    m_rubber->set_mode(0);
  }

  update_mouse_icon();
}

bool
EditorToolboxWidget::is_rubber_tool_selected() const
{
  if (m_editor.get_editor_mode() == EditorMode::TILE)
    return m_editor.get_tile_selection()->erases_tiles();

  return m_editor.get_selected_object_class_name().empty();
}

void
EditorToolboxWidget::set_mouse_tool()
{
  if (m_editor.get_editor_mode() == EditorMode::OBJECT)
  {
    set_input_mode(InputMode::SINGLE);
    m_editor.set_selected_object_class_name("#move");
  }
  else if (m_editor.get_project()->is_sector_set())
  {
    m_editor.set_editor_mode(EditorMode::TILE);
    auto tile_selection = m_editor.get_tile_selection();
    if (tile_selection && tile_selection->erases_tiles())
    {
      auto active_tilegroup = m_tilebox->get_active_tile_group();
      auto tile_id = 1;
      if (active_tilegroup->tiles.size())
      {
        tile_id = active_tilegroup->tiles[0];
      }
      tile_selection->set_tile(tile_id);
      m_editor.get_overlay_widget()->update_autotileset();
    }
  }
  update_mouse_icon();
}

bool
EditorToolboxWidget::on_mouse_motion(const SDL_MouseMotionEvent& motion)
{
  if (m_editor.get_editor_mode() == EditorMode::TILE &&
      m_tile_groups_dropdown->on_mouse_motion(motion))
  {
    return true;
  }

  if (m_editor.get_editor_mode() == EditorMode::OBJECT &&
      m_object_groups_dropdown->on_mouse_motion(motion))
  {
    return true;
  }

  if (m_editor.get_editor_mode() == EditorMode::TILE &&
      m_brushes_list_widget->on_mouse_motion(motion))
  {
    return true;
  }

  if (m_tilebox->on_mouse_motion(motion))
  {
    m_has_mouse_focus = true;
    return false; // The layers widget wouldn't be able to scroll otherwise.
  }

  const Vector mouse_pos = VideoSystem::current()->get_viewport().to_logical(motion.x, motion.y);
  const float relative_x = mouse_pos.x - m_pos_x;
  m_has_mouse_focus = relative_x > 0;

  return false;
}

void
EditorToolboxWidget::update_last_active_group()
{
  switch (m_hovered_item)
  {
    case HoveredItem::TILEGROUP:
      m_last_active_group = HoveredItem::TILEGROUP;
      return;
    case HoveredItem::OBJECTS:
      m_last_active_group = HoveredItem::OBJECTS;
      return;
    default:
      break;
  }

  if (m_last_active_group != HoveredItem::TILEGROUP &&
      m_last_active_group != HoveredItem::OBJECTS)
  {
    m_last_active_group = HoveredItem::TILEGROUP;
  }
}

void
EditorToolboxWidget::switch_current_group(int dir)
{
  update_last_active_group();
  auto editor_project = m_editor.get_project();
  auto level = editor_project->get_level();

  switch (m_last_active_group)
  {
    case HoveredItem::TILEGROUP:
      if (editor_project->get_tileset()->get_tilegroups().size() > 1)
      {
        m_tilebox->change_tile_group(dir);
      }
      else
      {
        select_tile_group(0);
      }
      break;

    case HoveredItem::OBJECTS:
      if ((level->is_worldmap() && m_tilebox->get_object_info().get_num_worldmap_groups() > 1) ||
          (!level->is_worldmap() && m_tilebox->get_object_info().get_num_level_groups() > 1))
      {
        m_tilebox->change_object_group(dir);
      }
      else
      {
        if (level->is_worldmap())
          select_object_group(m_tilebox->get_object_info().get_first_worldmap_group_index());
        else
          select_object_group(0);
      }
      break;

    default:
      break;
  }
}

bool
EditorToolboxWidget::on_mouse_wheel(const SDL_MouseWheelEvent& wheel)
{
  if (m_hovered_item == HoveredItem::TILEGROUP ||
      m_hovered_item == HoveredItem::OBJECTS)
    switch_current_group(wheel.y > 0 ? -1 : 1);

  return m_tilebox->on_mouse_wheel(wheel);
}

void
EditorToolboxWidget::on_window_resize()
{
  m_pos_x = static_cast<float>(SCREEN_WIDTH - 128);
  m_brushes_list_widget->recalculate_item_position_and_size();
  m_brushes_list_widget->set_area(Rectf(Vector(m_pos_x, SCREEN_HEIGHT * .6f),
                                        Vector(SCREEN_WIDTH * 1.f, SCREEN_HEIGHT * 1.f)));

  m_tilebox->set_rect(Rectf(Vector(m_pos_x, 32.f),
                            Vector(SCREEN_WIDTH * 1.f, SCREEN_HEIGHT * .6f)));

  m_tilebox->on_window_resize();

  auto dropdown_selector_rect = Rectf(m_pos_x, 6.f, SCREEN_WIDTH, 26.f);
  m_tile_groups_dropdown->set_rect(dropdown_selector_rect);
  m_object_groups_dropdown->set_rect(dropdown_selector_rect);
}

void
EditorToolboxWidget::setup()
{
  m_tilebox->setup();

  on_window_resize();
  m_tilebox->get_tiles()->set_tile(0);
}

void
EditorToolboxWidget::select_tile_group(int id)
{
  m_editor.set_editor_mode(EditorMode::TILE);
  m_tilebox->select_tile_group(id);
  load_brushes_for_current_tilegroup();
  update_mouse_icon();
}

void
EditorToolboxWidget::select_object_group(int id)
{
  m_editor.set_editor_mode(EditorMode::OBJECT);
  m_tilebox->select_object_group(id);
  update_mouse_icon();
}

void
EditorToolboxWidget::select_last_tile_group()
{
  m_tilebox->select_last_tile_group();
}

void
EditorToolboxWidget::select_last_object_group()
{
  m_tilebox->select_last_object_group();
}

InputMode
EditorToolboxWidget::get_input_mode() const
{
  return (InputMode)m_input_mode->get_mode();
}

void
EditorToolboxWidget::set_input_mode(InputMode mode)
{
  m_input_mode->set_mode((int)mode);
  update_mouse_icon();
}

std::string
EditorToolboxWidget::get_tileselect_draw_mode_icon() const
{
  switch(m_input_mode->get_mode())
  {
    case 0:
    default:
      return "images/engine/editor/select-mode0.png";
    
    case 1:
      return "images/engine/editor/select-mode1.png";

    case 2:
      return "images/engine/editor/select-mode2.png";

    case 3:
      return "images/engine/editor/select-mode3.png";
  }
}

std::string
EditorToolboxWidget::get_rubber_mode_icon() const
{
  switch(m_input_mode->get_mode())
  {
    case 0:
    default:
      return "images/engine/editor/rubber.png";
    
    case 1:
      return "images/engine/editor/box-rubber.png";

    case 2:
      return "images/engine/editor/fill-rubber.png";

    case 3:
      return "images/engine/editor/same-tile-rubber.png";
  }
}

ObjectMoveMode
EditorToolboxWidget::get_object_move_mode() const
{
  return (ObjectMoveMode)m_move_mode->get_mode();
}

void
EditorToolboxWidget::set_object_move_mode(ObjectMoveMode mode)
{
  m_move_mode->set_mode((int)mode);
  update_mouse_icon();
}

void
EditorToolboxWidget::update_mouse_icon()
{
  if (m_editor.get_project()->is_sector_set())
  {
    auto toolbar_widget = m_editor.get_toolbar_widget();

    if (is_rubber_tool_selected())
    {
      auto toolbar_rubber_button = toolbar_widget->get_rubber_button();
      toolbar_rubber_button->set_sprite(get_rubber_mode_icon());
    }
    else if (m_editor.get_editor_mode() == EditorMode::TILE)
    {
      auto toolbar_draw_button = toolbar_widget->get_draw_button();
      toolbar_draw_button->set_sprite(get_tileselect_draw_mode_icon());
    }
  }
  MouseCursor::current()->set_icon(get_mouse_icon()->get_current_surface());
}

ToolIcon*
EditorToolboxWidget::get_mouse_icon() const
{
  switch (m_editor.get_editor_mode())
  {
    case EditorMode::NONE:
    case EditorMode::OBJECT:
    {
      const std::string& object_class_name = m_editor.get_selected_object_class_name();
      const auto &node_marker_class_name = NodeMarker::class_name();

      if (object_class_name.empty())
        return m_rubber.get();

      if (object_class_name == node_marker_class_name)
        return m_node_marker_mode.get();

      return m_move_mode.get();
    }

    case EditorMode::TILE:
    {
      if (m_editor.get_tile_selection()->erases_tiles())
      {
        return m_rubber.get();
      }
      
      return m_input_mode.get();
    }

    default:
      return nullptr;
  }
}
