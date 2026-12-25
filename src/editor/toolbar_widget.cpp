//  SuperTux
//  Copyright (C) 2015 Hume2 <teratux.mail@gmail.com>
//                2024 Vankata453
//                2025 Tobias Markus <tobbi.bugs@gmail.com>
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

#include "editor/toolbar_widget.hpp"

#include "editor/button_widget.hpp"
#include "editor/editor.hpp"
#include "editor/editor_history_manager.hpp"
#include "editor/toolbox_widget.hpp"
#include "editor/menu_list/menu_list_item.hpp"
#include "editor/node_marker.hpp"
#include "editor/toolbar_zoom_widget.hpp"
#include "editor/tilebox.hpp"
#include "editor/tool_icon.hpp"
#include "gui/menu.hpp"
#include "gui/menu_manager.hpp"
#include "gui/mousecursor.hpp"
#include "gui/notification.hpp"
#include "supertux/colorscheme.hpp"
#include "supertux/game_object_change.hpp"
#include "supertux/gameconfig.hpp"
#include "supertux/globals.hpp"
#include "supertux/level.hpp"
#include "supertux/menu/menu_storage.hpp"
#include "supertux/menu/editor/save_as.hpp"
#include "supertux/resources.hpp"
#include "util/gettext.hpp"
#include "video/compositor.hpp"
#include "video/drawing_context.hpp"
#include "video/video_system.hpp"
#include "video/viewport.hpp"

using EditorMode = Editor::EditorMode;
using InputMode = Editor::InputMode;
using ObjectMoveMode = Editor::ObjectMoveMode;

EditorToolbarWidget::EditorToolbarWidget(Editor& editor) :
  m_editor(editor),
  m_undo_widget(),
  m_redo_widget(),
  m_rubber_widget(),
  m_draw_widget(),
  m_zoom_widget(),
  m_widgets()
{
  m_editor.add_on_editor_mode_change_callback([this](const EditorMode mode)
  {
    set_mode(mode);
  });
  auto open_button = create_open_button();
  auto save_button = create_save_button();
  auto mouse_tool = create_mouse_tool();
  auto draw_button = create_draw_button();
  auto erase_tool = create_rubber_button();
  auto autotile_button = create_autotile_button();
  auto grid_button = create_grid_button();
  auto show_button = create_show_button();

  m_rubber_widget = erase_tool.get();
  m_draw_widget = draw_button.get();

  std::array<std::unique_ptr<EditorToolbarButtonWidget>, 12> general_widgets =
  {
    // Undo button
    std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/undo.png",
                                                std::bind(&EditorHistoryManager::undo, m_editor.get_history_manager()),
                                                _("Undo")),

    std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/redo.png",
                                                std::bind(&EditorHistoryManager::redo, m_editor.get_history_manager()),
                                                _("Redo")),

    std::make_unique<EditorToolbarSeparator>(),

    // Open button
    std::move(open_button),

    // Save button
    std::move(save_button),

    // Play button
    std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/play_button.png", [this]
                                                { m_editor.test_level(); }, _("Test level")),

    std::make_unique<EditorToolbarSeparator>(),

    // Mode button
    std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/toggle_tile_object_mode.png", std::bind(&EditorToolbarWidget::toggle_tile_object_mode, this), _("Toggle between object and tile mode")),

    // Grid button,
    std::move(grid_button),

    // Button for toggling visibility of things
    std::move(show_button),

    std::make_unique<EditorToolbarSeparator>(),

    // Rubber button
    std::move(erase_tool)
  };

  std::array<std::unique_ptr<EditorToolbarButtonWidget>, 2> tile_mode_widgets =
  {
    std::move(draw_button),
    std::move(autotile_button)
  };

  std::array<std::unique_ptr<EditorToolbarButtonWidget>, 3> object_mode_widgets =
  {
    std::move(mouse_tool),

    // Path edit mode
    std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/path_node.png", [this]
    {
      const auto& node_marker_class = NodeMarker::class_name();
      m_editor.set_selected_object_class_name(node_marker_class);
    }, _("Path edit mode (Clicking adds path nodes to the selected object if it supports them)"))
  };

  m_undo_widget = general_widgets[0].get();
  m_redo_widget = general_widgets[1].get();

  m_undo_widget->set_disabled(true);
  m_redo_widget->set_disabled(true);

  for (auto &widget : general_widgets)
  {
    if (!widget)
    {
      continue;
    }

    widget->set_flat(true);
    m_widgets.push_back(std::move(widget));
  }

  for (auto &widget : tile_mode_widgets)
  {
    if (!widget)
    {
      continue;
    }

    widget->set_flat(true);
    widget->set_visible_in_object_mode(false);
    m_widgets.push_back(std::move(widget));
  }

  for (auto &widget : object_mode_widgets)
  {
    if (!widget)
    {
      continue;
    }

    widget->set_flat(true);
    widget->set_visible_in_tile_mode(false);
    m_widgets.push_back(std::move(widget));
  }

  auto zoom_widget = create_zoom_widget();
  m_zoom_widget = zoom_widget.get();
  m_widgets.push_back(std::make_unique<EditorToolbarSeparator>());
  m_widgets.push_back(std::move(zoom_widget));

  set_widget_positions();

  // auto code_widget = std::make_unique<EditorToolbarButtonWidget>(
  //   "images/engine/editor/select-mode3.png", Vector(320, 0), [this] {
  //     std::ostringstream level_ostream;
  //     Writer output_writer(level_ostream);
  //     m_level->save(output_writer);
  //     auto level_content = level_ostream.str();
  //     MenuManager::instance().push_menu(std::make_unique<ScriptMenu>(&level_content));
  //     log_warning << level_content << std::endl;
  //   });
  // m_widgets.insert(m_widgets.begin() + 10, std::move(code_widget));
}

void
EditorToolbarWidget::set_mode(const EditorMode& editor_mode)
{
  for(const auto& widget : m_widgets)
  {
    widget->set_visible(editor_mode == EditorMode::OBJECT ?
      widget->get_visible_in_object_mode() :
      widget->get_visible_in_tile_mode());
  }

  set_widget_positions();
}

void
EditorToolbarWidget::set_widget_positions()
{
  Vector widget_pos(0, 0);

  for(auto& widget : m_widgets)
  {
    if (widget->get_visible())
    {
      widget->set_position(widget_pos);
      widget_pos.x += widget->get_size().width;
    }
  }
}

std::unique_ptr<EditorToolbarButtonWidget>
EditorToolbarWidget::create_open_button() const
{
  auto editor_project = m_editor.get_project();

  auto open_level_enabled = [editor_project] {
    return editor_project->get_world() != nullptr && !editor_project->is_temp_level();
  };

  auto open_level = [editor_project, open_level_enabled] {
    if (!open_level_enabled())
      return;

    editor_project->check_unsaved_changes([]
    {
      MenuManager::instance().set_menu(MenuStorage::EDITOR_LEVEL_SELECT_MENU);
    });
  };
  auto open_button =
      std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/open_level.png", open_level, _("Open level"));
  auto menu_list = open_button->get_menu_list();

  auto open_level_item = std::make_unique<MenuListItem>(_("Open level..."), open_level);
  open_level_item->set_is_enabled_handler(open_level_enabled);

  menu_list->add_item(std::move(open_level_item));

  auto open_world = [editor_project]
  {
    editor_project->check_unsaved_changes([] {
      MenuManager::instance().set_menu(MenuStorage::EDITOR_LEVELSET_SELECT_MENU);
    });
  };
  auto open_world_item = std::make_unique<MenuListItem>(_("Open world..."), open_world);
  open_world_item->set_is_enabled_handler([editor_project]() {
    return !editor_project->is_worldmap();
  });
  menu_list->add_item(std::move(open_world_item));

  return open_button;
}

std::unique_ptr<EditorToolbarButtonWidget>
EditorToolbarWidget::create_save_button() const
{
  auto editor_project = m_editor.get_project();

  auto save_level = [editor_project] {
    editor_project->check_save_prerequisites([editor_project]() {
      MenuManager::instance().clear_menu_stack();
      editor_project->save_level();
    });
  };

  auto save_button =
      std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/save.png", save_level, _("Save level"));
  auto menu_list = save_button->get_menu_list();

  auto save_level_item = std::make_unique<MenuListItem>(
    editor_project->is_worldmap() ? _("Save Worldmap") : _("Save Level"), save_level);
  save_level_item->set_keyboard_shortcut(_("Ctrl+S"));

  menu_list->add_item(std::move(save_level_item));

  auto save_level_as = [editor_project]
  {
    editor_project->check_save_prerequisites([] {
      MenuManager::instance().set_menu(std::make_unique<EditorSaveAs>(true));
    });
  };
  auto save_level_as_item = std::make_unique<MenuListItem>(_("Save Level as..."), save_level_as);
  save_level_as_item->set_is_enabled_handler([editor_project]() {
    return !editor_project->is_worldmap();
  });
  menu_list->add_item(std::move(save_level_as_item));

  auto save_copy = [editor_project]
  {
    editor_project->check_save_prerequisites([] {
      MenuManager::instance().set_menu(std::make_unique<EditorSaveAs>(false));
    });
  };
  auto save_copy_item = std::make_unique<MenuListItem>(_("Save Copy..."), save_copy);
  save_copy_item->set_is_enabled_handler([editor_project]() {
    return !editor_project->is_worldmap() && !editor_project->is_temp_level();
  });
  menu_list->add_item(std::move(save_copy_item));

  return save_button;
}

std::unique_ptr<EditorToolbarButtonWidget>
EditorToolbarWidget::create_grid_button() const
{
  auto grid_button =
    std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/grid_button.png", []{},
      _("Change grid size"));

  auto menu_list = grid_button->get_menu_list();

  auto snap_grid_sizes = {
    _("No Grid"),
    _("Tiny Grid (4px)"),
    _("Small Grid (8px)"),
    _("Medium Grid (16px)"),
    _("Large Grid (32px)")
  };

  int grid_size_idx = 0;

  for (const auto &grid_size : snap_grid_sizes)
  {
    auto on_click = [grid_size_idx]
    {
      if (grid_size_idx == 0)
      {
        g_config->editor_render_grid = false;
        return;
      }
      g_config->editor_render_grid = true;
      g_config->editor_selected_snap_grid_size = grid_size_idx - 1;
    };

    auto is_selected = [grid_size_idx]
    {
      auto show_grid = g_config->editor_render_grid;
      return (grid_size_idx == 0 && !show_grid) ||
             (show_grid && g_config->editor_selected_snap_grid_size == grid_size_idx - 1);
    };

    auto menu_item = std::make_unique<MenuListItem>(grid_size, on_click);
    menu_item->set_is_selected_handler(is_selected);

    menu_list->add_item(std::move(menu_item));
    grid_size_idx++;
  }

  menu_list->add_separator();

  auto snap_to_grid = []() { g_config->editor_snap_to_grid = !g_config->editor_snap_to_grid; };
  auto menu_item = std::make_unique<MenuListItem>(_("Snap To Grid"), snap_to_grid);
  menu_item->set_is_selected_handler([]{ return g_config->editor_snap_to_grid; });

  menu_list->add_item(std::move(menu_item));

  return grid_button;
}

std::unique_ptr<EditorToolbarButtonWidget>
EditorToolbarWidget::create_show_button() const
{
  auto show_hide_button =
    std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/eye_button.png", []{},
      _("Show / hide objects"));

  auto menu_list = show_hide_button->get_menu_list();

  auto toggle_background = [] { g_config->editor_render_background = !g_config->editor_render_background; };
  auto show_background_item = std::make_unique<MenuListItem>(_("Draw Background"), toggle_background);
  show_background_item->set_is_selected_handler([] { return g_config->editor_render_background; });
  menu_list->add_item(std::move(show_background_item));

  auto toggle_animations = [] { g_config->editor_render_animations = !g_config->editor_render_animations; };
  auto show_animations_item = std::make_unique<MenuListItem>(_("Draw Animations"), toggle_animations);
  show_animations_item->set_is_selected_handler([] { return g_config->editor_render_animations; });
  menu_list->add_item(std::move(show_animations_item));

  auto toggle_lighting = [] { Compositor::s_render_lighting = !Compositor::s_render_lighting; };
  auto show_lighting_item = std::make_unique<MenuListItem>(_("Draw Lighting"), toggle_lighting);
  show_lighting_item->set_is_selected_handler([] { return Compositor::s_render_lighting; });
  menu_list->add_item(std::move(show_lighting_item));

  auto toggle_draggables = [this]
  {
    auto draggables_visible = m_editor.get_draggables_visible();
    m_editor.set_draggables_visible(!draggables_visible);
  };
  auto show_draggables_item = std::make_unique<MenuListItem>(_("Draw Draggables"), toggle_draggables);
  show_draggables_item->set_is_selected_handler([this] { return m_editor.get_draggables_visible(); });
  show_draggables_item->set_keyboard_shortcut(_("Ctrl+H"));
  menu_list->add_item(std::move(show_draggables_item));

  auto toggle_deprecated = [] { g_config->editor_show_deprecated_tiles = !g_config->editor_show_deprecated_tiles; };
  auto show_deprecated_item = std::make_unique<MenuListItem>(_("Draw Deprecated Tiles"), toggle_deprecated);
  show_deprecated_item->set_is_selected_handler([] { return g_config->editor_show_deprecated_tiles; });
  menu_list->add_item(std::move(show_deprecated_item));

  return show_hide_button;
}

std::unique_ptr<EditorToolbarButtonWidget>
EditorToolbarWidget::create_draw_button() const
{
  auto toolbox_widget = m_editor.get_toolbox_widget();
  auto on_draw_tool_button_click = [toolbox_widget]()
  {
    toolbox_widget->set_input_mode(InputMode::SINGLE);
    toolbox_widget->set_mouse_tool();
  };
  auto draw_tool =
      std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/select-mode0.png",
                                                  on_draw_tool_button_click, _("Delete the tile or object under the mouse"));
  auto is_draw_tool_selected = [this]
  {
    return !m_editor.get_tile_selection()->erases_tiles();
  };
  draw_tool->set_selected_function(is_draw_tool_selected);
  auto menu_list = draw_tool->get_menu_list();

  auto is_draw_selected =
  [this]
  {
    return m_editor.get_input_mode() == InputMode::SINGLE &&
      !m_editor.get_toolbox_widget()->is_rubber_tool_selected();
  };
  auto draw = [toolbox_widget]
  {
    toolbox_widget->set_input_mode(InputMode::SINGLE);
    toolbox_widget->set_mouse_tool();
  };

  auto draw_item = std::make_unique<MenuListItem>(_("Draw"), draw,
                      "images/engine/editor/select-mode0.png", Rectf());
  draw_item->set_is_selected_handler(is_draw_selected);
  draw_item->set_draw_selected_indicator(false);
  menu_list->add_item(std::move(draw_item));

  auto is_box_draw_selected =
  [this]
  {
    return m_editor.get_input_mode() == InputMode::BOX &&
      !m_editor.get_toolbox_widget()->is_rubber_tool_selected();
  };
  auto box_draw = [toolbox_widget]
  {
    toolbox_widget->set_input_mode(InputMode::BOX);
    toolbox_widget->set_mouse_tool();
  };
  auto box_draw_item = std::make_unique<MenuListItem>(_("Box Draw"), box_draw,
                          "images/engine/editor/select-mode1.png", Rectf());
  box_draw_item->set_is_selected_handler(is_box_draw_selected);
  box_draw_item->set_draw_selected_indicator(false);
  menu_list->add_item(std::move(box_draw_item));

  auto is_fill_draw_selected =
  [this]
  {
    return m_editor.get_input_mode() == InputMode::FILL &&
      !m_editor.get_toolbox_widget()->is_rubber_tool_selected();
  };
  auto fill = [toolbox_widget]
  {
    toolbox_widget->set_input_mode(InputMode::FILL);
    toolbox_widget->set_mouse_tool();
  };
  auto fill_draw_item = std::make_unique<MenuListItem>(_("Fill"), fill,
                            "images/engine/editor/select-mode2.png", Rectf());
  fill_draw_item->set_is_selected_handler(is_fill_draw_selected);
  fill_draw_item->set_draw_selected_indicator(false);
  menu_list->add_item(std::move(fill_draw_item));

  auto is_same_tile_replace_selected =
  [this]
  {
    return m_editor.get_input_mode() == InputMode::REPLACE &&
      !m_editor.get_toolbox_widget()->is_rubber_tool_selected();
  };
  auto same_tile_replace = [toolbox_widget]
  {
    toolbox_widget->set_input_mode(InputMode::REPLACE);
    toolbox_widget->set_mouse_tool();
  };
  auto same_tile_draw_item = std::make_unique<MenuListItem>(_("Same Tile Replace"), same_tile_replace,
                                "images/engine/editor/select-mode3.png", Rectf());
  same_tile_draw_item->set_is_selected_handler(is_same_tile_replace_selected);
  same_tile_draw_item->set_draw_selected_indicator(false);
  menu_list->add_item(std::move(same_tile_draw_item));

  return draw_tool;
}

std::unique_ptr<EditorToolbarButtonWidget>
EditorToolbarWidget::create_rubber_button() const
{
  auto toolbox_widget = m_editor.get_toolbox_widget();
  auto erase = [toolbox_widget]
  {
    toolbox_widget->set_input_mode(InputMode::SINGLE);
    toolbox_widget->set_rubber_tool();
  };

  auto erase_tool =
      std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/rubber.png", erase,
                                                  _("Delete the tile or object under the mouse"));
  auto is_erase_tool_selected = [this]
  {
    return m_editor.get_toolbox_widget()->is_rubber_tool_selected();
  };
  erase_tool->set_selected_function(is_erase_tool_selected);
  auto menu_list = erase_tool->get_menu_list();

  auto is_erase_selected =
  [this]
  {
    return m_editor.get_input_mode() == InputMode::SINGLE &&
      m_editor.get_toolbox_widget()->is_rubber_tool_selected();
  };
  auto erase_item = std::make_unique<MenuListItem>(_("Erase"), erase,
                      "images/engine/editor/rubber.png", Rectf());
  erase_item->set_is_selected_handler(is_erase_selected);
  erase_item->set_draw_selected_indicator(false);
  menu_list->add_item(std::move(erase_item));

  auto box_erase = [toolbox_widget]
  {
    toolbox_widget->set_input_mode(InputMode::BOX);
    toolbox_widget->set_rubber_tool();
  };
  auto box_erase_item = std::make_unique<MenuListItem>(_("Box Erase"), box_erase,
                          "images/engine/editor/box-rubber.png", Rectf());
  auto is_box_erase_selected =
  [this]
  {
    return m_editor.get_input_mode() == InputMode::BOX &&
      m_editor.get_toolbox_widget()->is_rubber_tool_selected();
  };
  box_erase_item->set_is_selected_handler(is_box_erase_selected);
  box_erase_item->set_draw_selected_indicator(false);
  menu_list->add_item(std::move(box_erase_item));

  auto is_tile_mode = [this]
  {
    return m_editor.get_editor_mode() == EditorMode::TILE;
  };

  auto fill_erase = [toolbox_widget]
  {
    toolbox_widget->set_input_mode(InputMode::FILL);
    toolbox_widget->set_rubber_tool();
  };
  auto is_fill_erase_selected =
  [this]
  {
    return m_editor.get_input_mode() == InputMode::FILL &&
      m_editor.get_toolbox_widget()->is_rubber_tool_selected();
  };
  auto fill_erase_item = std::make_unique<MenuListItem>(_("Fill Erase"), fill_erase,
                            "images/engine/editor/fill-rubber.png", Rectf());
  fill_erase_item->set_is_enabled_handler(is_tile_mode);
  fill_erase_item->set_is_selected_handler(is_fill_erase_selected);
  fill_erase_item->set_draw_selected_indicator(false);
  menu_list->add_item(std::move(fill_erase_item));

  auto same_tile_erase = [toolbox_widget]
  {
    toolbox_widget->set_input_mode(InputMode::REPLACE);
    toolbox_widget->set_rubber_tool();
  };
  auto is_same_tile_erase_selected =
  [this]
  {
    return m_editor.get_input_mode() == InputMode::REPLACE &&
      m_editor.get_toolbox_widget()->is_rubber_tool_selected();
  };
  auto same_tile_erase_item = std::make_unique<MenuListItem>(_("Same Tile Erase"), same_tile_erase,
                                "images/engine/editor/same-tile-rubber.png", Rectf());
  same_tile_erase_item->set_is_enabled_handler(is_tile_mode);
  same_tile_erase_item->set_is_selected_handler(is_same_tile_erase_selected);
  same_tile_erase_item->set_draw_selected_indicator(false);
  menu_list->add_item(std::move(same_tile_erase_item));

  return erase_tool;
}

std::unique_ptr<EditorToolbarButtonWidget>
EditorToolbarWidget::create_mouse_tool() const
{
  auto toolbox_widget = m_editor.get_toolbox_widget();
  auto set_move_mode = [toolbox_widget]
  {
    toolbox_widget->set_mouse_tool();
    toolbox_widget->set_object_move_mode(ObjectMoveMode::MOVE);
  };

  auto mouse_tool = // Mouse select button
      std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/arrow.png", set_move_mode,
                                                  _("Select or move the object under the mouse"));
  auto is_mouse_tool_selected = [this]
  {
    return m_editor.get_selected_object_class_name() == "#move";
  };
  mouse_tool->set_selected_function(is_mouse_tool_selected);

  auto set_duplicate_mode = [toolbox_widget]
  {
    toolbox_widget->set_mouse_tool();
    toolbox_widget->set_object_move_mode(ObjectMoveMode::DUPLICATE);
  };

  auto menu_list = mouse_tool->get_menu_list();

  auto move_mode_item = std::make_unique<MenuListItem>(_("Select Mode"), set_move_mode,
                                                       "images/engine/editor/move-mode0.png", Rectf());
  move_mode_item->set_is_selected_handler([toolbox_widget]
    { return toolbox_widget->get_object_move_mode() == ObjectMoveMode::MOVE; });
  move_mode_item->set_draw_selected_indicator(false);
  menu_list->add_item(std::move(move_mode_item));

  auto duplicate_mode_item = std::make_unique<MenuListItem>(_("Duplicate Mode"), set_duplicate_mode,
                                                            "images/engine/editor/move-mode1.png", Rectf());
  duplicate_mode_item->set_is_selected_handler([toolbox_widget]
    { return toolbox_widget->get_object_move_mode() == ObjectMoveMode::DUPLICATE; });
  duplicate_mode_item->set_draw_selected_indicator(false);
  menu_list->add_item(std::move(duplicate_mode_item));
  // Duplicate mode
  //std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/move-mode1.png", [toolbox_widget]
  //                                            { toolbox_widget->set_object_move_mode(ObjectMoveMode::DUPLICATE); }, _("Duplicate mode (Clicking duplicates the object under the mouse)")),

  return mouse_tool;
}

std::unique_ptr<EditorToolbarButtonWidget>
EditorToolbarWidget::create_autotile_button() const
{
  auto overlay_widget = m_editor.get_overlay_widget();
  auto toggle_autotile = [overlay_widget]()
  {
    auto autotile_mode = overlay_widget->get_is_autotile_mode();
    overlay_widget->set_is_autotile_mode(!autotile_mode);
  };

  // TODO: "Blue A" graphics are a placeholder until someone comes up with a better icon for autotile mode
  auto autotile_tool =
      std::make_unique<EditorToolbarButtonWidget>("images/engine/editor/bluea.png",
                                                  toggle_autotile,
                                                  _("Toggle autotile mode on / off"));
  auto is_autotile_selected = [overlay_widget]()
  {
    return overlay_widget->get_is_autotile_mode();
  };
  autotile_tool->set_selected_function(is_autotile_selected);

  return autotile_tool;
}

std::unique_ptr<EditorToolbarZoomWidget>
EditorToolbarWidget::create_zoom_widget() const
{
  return std::make_unique<EditorToolbarZoomWidget>();
}

void
EditorToolbarWidget::toggle_tile_object_mode()
{
  m_editor.set_editor_mode(
    m_editor.get_editor_mode() == EditorMode::OBJECT ? EditorMode::TILE : EditorMode::OBJECT);
}

bool
EditorToolbarWidget::event(const SDL_Event& ev)
{
  for(const auto& widget : m_widgets)
  {
    if (widget->event(ev))
      return true;
  }

  auto event_handling = m_editor.get_event_handling();
  auto has_mouse_focus = get_area().contains(event_handling->get_mouse_pos());
  if ((ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
      has_mouse_focus)
  {
    return true;
  }

  if (ev.type == SDL_EVENT_MOUSE_MOTION && !has_mouse_focus)
  {
    m_editor.get_status_bar()->set_label("");
  }

  return false;
}

void
EditorToolbarWidget::update(float dt_sec)
{
  for(const auto& widget : m_widgets)
  {
    widget->update(dt_sec);
  }
}

bool
EditorToolbarWidget::has_focus() const
{
  return m_zoom_widget->has_focus();
}

void
EditorToolbarWidget::draw(DrawingContext& context)
{
  if (!g_config->editor_show_toolbar_widgets)
    return;

  context.color().set_blur(g_config->editor_blur);
  context.color().draw_filled_rect(get_area(), g_config->editorcolor, LAYER_GUI - 5);
  context.color().set_blur(0);

  for(const auto& widget : m_widgets)
  {
    widget->draw(context);
  }
}

void
EditorToolbarWidget::set_undo_disabled(bool state)
{
  if (m_undo_widget)
    m_undo_widget->set_disabled(state);
}

void
EditorToolbarWidget::set_redo_disabled(bool state)
{
  if (m_redo_widget)
    m_redo_widget->set_disabled(state);
}

void
EditorToolbarWidget::set_undo_changes(const std::vector<GameObjectChangeSet>& changes)
{
  auto history_manager = Editor::current()->get_history_manager();
  auto menu_list = m_undo_widget->get_menu_list();
  menu_list->clear_items();

  int steps = 1;

  std::for_each(changes.rbegin(), changes.rend(), [&steps, menu_list, history_manager](const auto &change)
  {
    auto callback = [steps, history_manager]()
    {
      for(int i = 0; i < steps; i++)
      {
        history_manager->undo();
      }
    };

    auto _change = change.changes.begin();
    auto label = _change->to_string();
    auto item = std::make_unique<MenuListItem>(label, callback);
    menu_list->add_item(std::move(item));
    steps++;
  });
  menu_list->recalculate_item_position_and_size();

  set_undo_disabled(changes.empty());
}

void
EditorToolbarWidget::set_redo_changes(const std::vector<GameObjectChangeSet>& changes)
{
  auto history_manager = Editor::current()->get_history_manager();
  auto menu_list = m_redo_widget->get_menu_list();
  menu_list->clear_items();

  int steps = 1;
  std::for_each(changes.rbegin(), changes.rend(), [&steps, menu_list, history_manager](const auto &change)
  {
    auto callback = [steps, history_manager]()
    {
      for(int i = 0; i < steps; i++)
      {
        history_manager->redo();
      }
    };

    auto _change = change.changes.begin();
    auto label = _change->to_string();
    auto item = std::make_unique<MenuListItem>(label, callback);
    menu_list->add_item(std::move(item));
    steps++;
  });
  menu_list->recalculate_item_position_and_size();

  set_redo_disabled(changes.empty());
}
