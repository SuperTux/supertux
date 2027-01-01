//  SuperTux
//  Copyright (C) 2015 Hume2 <teratux.mail@gmail.com>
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

#include <functional>
#include <vector>
#include <string>

#include "editor/editor_project.hpp"
#include "editor/tilebox.hpp"
#include "editor/overlay_widget.hpp"
#include "interface/control.hpp"
#include "supertux/screen.hpp"
#include "supertux/world.hpp"
#include "util/currenton.hpp"
#include "util/file_system.hpp"
#include "util/log.hpp"
#include "util/script_manager.hpp"
#include "util/string_util.hpp"
#include "video/surface_ptr.hpp"

class EditorToolbarWidget;
class EditorToolbarButtonWidget;
class EditorToolboxWidget;
class EditorCamera;
class EditorHistoryManager;
class EditorLayersWidget;
class EditorPropertiesPanel;
class TileSelection;
class EditorTileConverter;
class EditorEventHandling;

class GameObject;
class Level;
class ObjectGroup;
class Path;
class Savegame;
class Sector;
class TileSet;
class World;

class Editor final : public Screen,
                     public Currenton<Editor>
{
private:
  friend class EditorTileConverter;

public:

  /**
   * EditorMode defines what we're currently editing
   */
  enum class EditorMode { NONE, TILE, OBJECT };

  /**
   * ObjectMoveMode defines how dragged objects are handled
   */
  enum class ObjectMoveMode { MOVE, DUPLICATE };

  /**
   * InputMode defines what happens when a user clicks on the editor area
   */
  enum class InputMode { SINGLE, BOX, FILL, REPLACE };

public:
  using exit_callback_t = std::function<void()>;

  static bool is_active();

public:
  static bool s_resaving_in_progress;

public:
  Editor();
  ~Editor() override;

  virtual void draw(Compositor&) override;
  virtual void update(float dt_sec, const Controller& controller) override;

  virtual void setup() override;
  virtual void leave() override;

  virtual IntegrationStatus get_status() const override;

  bool get_enabled() const { return m_enabled; }
  void set_enabled(bool enabled) { m_enabled = enabled; }

  bool has_focus() const;
  void event(const SDL_Event& ev) override;
  void on_window_resize() override;

  inline EditorCamera* get_camera() const { return m_camera; }
  inline EditorHistoryManager* get_history_manager() const { return m_history_manager; }
  inline ScriptManager get_script_manager() const { return m_script_manager; }

  inline EditorOverlayWidget* get_overlay_widget() const { return m_overlay_widget; }
  inline EditorToolboxWidget* get_toolbox_widget() const { return m_toolbox_widget; }
  inline EditorToolbarWidget* get_toolbar_widget() const { return m_toolbar_widget; }
  inline EditorLayersWidget* get_layers_widget() const { return m_layers_widget; }
  inline InterfaceLabel* get_status_bar() const { return m_status_bar; }
  EditorTilebox &get_tilebox() const;
  TileSelection *get_tile_selection() const;

  inline EditorPropertiesPanel* get_properties_panel() const { return m_properties_panel; }
  inline EditorMode get_editor_mode() const { return m_editor_mode; }
  void set_editor_mode(const EditorMode &editor_mode);

  InputMode get_input_mode() const;
  ObjectMoveMode get_object_move_mode() const;

  /**
   * Returns the class name of the current selected object
   * @return class name of the currently selected object
   * @see \code{GameObject::get_class();} and child classes
   */
  inline const std::string& get_selected_object_class_name() const
  {
    return m_selected_object_class_name;
  }

  /**
   * Sets the "class" of the current selected object
   * @param object_class_name The class name of the current selected object
   * @see \code{GameObject::get_class();} and child classes
   */
  inline void set_selected_object_class_name(const std::string& object_class_name)
  {
    m_selected_object_class_name = object_class_name;
  }

  /**
   * Callback function that gets called after a level has been set
   */
  void on_level_set();

  inline bool is_testing_level() const { return m_testing_level; }
  inline void disable_testing() { m_testing_disabled = true; }

  EditorTileConverter* get_tile_converter() const { return m_tile_converter.get(); }
  EditorProject* get_project() const { return m_project.get(); }
  EditorEventHandling* get_event_handling() const { return m_event_handling.get(); }

  void set_selected_object(GameObject *object);
  GameObject *get_selected_object() const { return m_selected_object.get(); }

  void set_test_position(const std::optional<std::pair<std::string, Vector>>& test_position)
  {
    m_test_position = test_position;
  }

  const std::optional<std::pair<std::string, Vector>>& get_test_position() const
  {
    return m_test_position;
  }

  // TODO: Move elsewhere (?) EditorInputCenter perhaps?
  bool get_draggables_visible() const { return m_draggables_visible; }
  void set_draggables_visible(bool draggables_visible)
  {
    m_draggables_visible = draggables_visible;
    if (!m_draggables_visible)
      m_draggables_visible_hint_timer.start(6.7f);
  }

  /**
   * @param filename                If non-empty, save to this file instead.
   * @param set_as_current_filename If true, the current project's filename
   *                                  gets set to the new filename.
   */
  void test_level(const std::optional<std::pair<std::string, Vector>>& test_pos = std::nullopt);

  /**
   * Deactivates the editor so that it doesn't receive
   * any keyboard or mouse events (e.g. when a menu is shown)
   */
  void deactivate();

  /**
   * Method that gets called after the editor was reactivated
   * after testing a level
   */
  void reactivate_after_level_test();

  /**
   * Method that gets called after reactivating after showing
   * the menu
   */
  void reactivate_after_menu_close();

  /**
   * Opens the particle editor
   */
  void open_particle_editor();

  /**
   * Exits the editor
   */
  void exit();

  inline void set_on_exit_callback(exit_callback_t exit_callback) {
    m_on_exit_callback = exit_callback;
  }

  /**
   * @brief Adds a callback that gets executed when the current editor mode changed (from Tile to Object mode or vice versa)
   *
   * @param callback Callback function to add
   */
  inline void add_on_editor_mode_change_callback(const std::function<void(EditorMode)>& callback) {
    m_on_editor_mode_change_callbacks.push_back(callback);
  }

private:

  /**
   * Draws the contents of the current sector
   * @param context The current DrawingContext instance
   */
  void draw_sector(DrawingContext &context);

  /**
   * Draws the current mouse pointer (and in some circumstances the "Test here" icon)
   * on top of the currently displayed sector
   * @param context The current DrawingContext instance
   */
  void draw_mouse_pointer(DrawingContext &context);

  /**
   * Draws a selection border around the currently selected object
   * @param context The current DrawingContext instance
   */
  void draw_selection_border(DrawingContext& context);

  /**
   * Prepares the widget that are used in the editor
   */
  void prepare_widgets();

  /**
   * Prepares the callbacks that are used in the editor
   */
  void prepare_callbacks();

public:
  bool m_tilebox_something_selected;

private:
  exit_callback_t m_on_exit_callback;
  std::vector<std::function<void(EditorMode)>> m_on_editor_mode_change_callbacks;
  ScriptManager m_script_manager;
  bool m_testing_disabled;
  bool m_testing_level;
  bool m_after_setup; // Set to true after setup function finishes and to false after leave function finishes

  std::optional<std::pair<std::string, Vector>> m_test_position;
  std::vector<std::unique_ptr<Widget> > m_widgets;

  EditorCamera* m_camera;
  EditorOverlayWidget *m_overlay_widget;
  EditorToolboxWidget* m_toolbox_widget;
  EditorLayersWidget* m_layers_widget;
  EditorToolbarWidget* m_toolbar_widget;
  EditorPropertiesPanel* m_properties_panel;
  InterfaceLabel* m_status_bar;
  EditorHistoryManager* m_history_manager;

  std::unique_ptr<EditorProject> m_project;
  std::unique_ptr<EditorTileConverter> m_tile_converter;
  std::unique_ptr<EditorEventHandling> m_event_handling;

  TypedUID<GameObject> m_selected_object;
  std::string m_selected_object_class_name;

  bool m_enabled;
  bool m_needs_tile_deprecation_check;
  EditorMode m_editor_mode;
  SurfacePtr m_bgr_surface;

  bool m_draggables_visible;
  Timer m_draggables_visible_hint_timer;

  SpritePtr m_test_icon;

private:
  Editor(const Editor&) = delete;
  Editor& operator=(const Editor&) = delete;
};
