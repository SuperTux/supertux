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

#include "supertux/constants.hpp"
#include "supertux/level.hpp"
#include "supertux/levelset.hpp"
#include "supertux/level_parser.hpp"
#include "supertux/tile_set.hpp"
#include "supertux/world.hpp"
#include "util/file_system.hpp"
#include "util/string_util.hpp"

#include <string>

class EditorProject
{
private:
  /**
   * Checks if the filename belongs to an autosave file
   * @return true if the filename is an autosave file, otherwise false
   */
  static bool is_autosave_file(const std::string& filename) {
    return StringUtil::has_suffix(filename, "~");
  }

  /**
   * Returns the level's filename from an autosave file
   * @param filename filename of the level
   */
  static std::string get_level_filename_from_autosave(const std::string& filename) {
    return is_autosave_file(filename) ? filename.substr(0, filename.size() - 1) : filename;
  }

  /**
   * Returns the autosave filename from a level's filename
   * @param filename filename of the level
   */
  static std::string get_autosave_from_level_filename(const std::string& filename) {
    return is_autosave_file(filename) ? filename : filename + "~";
  }

public:
  EditorProject();

  /**
   * Function to be called when setting up the editor
   * (mainly loads the last level)
   */
  void setup();

  /**
   * Loads the level to start the editor with. This is either
   * the last level that was edited or a temporary level
   */
  void load_initial_level();

  /**
   * Returns the current project's world instance
   */
  inline World* get_world() const { return m_world.get(); }

  /**
   * Sets the current world for this project
   * @param world The world to set as current world
   */
  inline void set_world(std::unique_ptr<World> world) { m_world = std::move(world); }

  /**
   * Returns the level directory of the currently edited level
   */
  std::string get_level_directory() const;

  /**
   * Returns the levels belonging to the current world
   * @param parse_level_names If true, will also parse the names of each level in the levelset
   */
  std::unique_ptr<Levelset> get_world_levelset(bool parse_level_names);

  /**
   * Returns the levels belonging to the specific world
   * @param world The world to get the levels from
   * @param parse_level_names If true, will also parse the names of each level in the levelset
   */
  std::unique_ptr<Levelset> get_world_levelset(World* world, bool parse_level_names);

  /**
   * Returns the filename of the current level
   */
  inline const std::string& get_level_filename() const { return m_level_filename; }

  /**
   * Sets the filename of the current level
   * @param filename The filename to set
   */
  inline void set_level_filename(const std::string& filename) { m_level_filename = filename; }

  /**
   * Loads a level from the specified filename
   * @param level_filename Filename to load the level from
   */
  void load_level_from_filename(const std::string &level_filename);

  /**
   * Returns the complete path of the current level
   */
  std::string get_level_path() const;

  /**
   * Reads the contents of the world directory and saves a file list to the internal
   * `m_world_files_list` vector
   */
  void update_world_files_list();

  /**
   * Returns a list of the files contained in the world
   */
  const std::vector<std::string>& get_world_files_list() const;

  /**
   * Returns the currently edited level
   */
  inline Level* get_level() const { return m_level.get(); }

  /**
   * Parses the current level file and returns a Level instance
   * @return Level instance of the parsed level file.
   */
  std::unique_ptr<Level> get_level_from_current_level_filename();

  /**
   * Sets the currently edited level
   * @param level The level to set as currently edited level
   */
  void set_level(std::unique_ptr<Level> level);

  /**
   * Adds a callback function that gets executed once a level was set
   * @param callback Callback function to add.
   */
  void add_level_set_callback(const std::function<void()>& callback)
  {
    m_on_level_set_callbacks.push_back(callback);
  }

  /**
   * Reloads the current level from the latest autosave
   */
  void reload_level();

  /**
   * Returns ""true"" if a level is currently loaded, otherwise false
   */
  inline bool is_level_loaded() const { return m_is_level_loaded; }

  /**
   * Returns ""true"" if a sector is currently set, otherwise false
   */
  inline bool is_sector_set() const { return m_is_sector_set; }

  /**
   * Creates an empty world for temporary levels
   * @return Empty world
   */
  std::unique_ptr<World> create_empty_world();

  /**
   * Sets the current project to an empty level with default values
   */
  void create_empty_project();

  /**
   * Returns ""true"" when the current level is a temporary level
   * that hasn't been saved yet.
   */
  inline bool is_temp_level() const { return m_is_temp_level; }

  /**
   * Returns ""true"", when the current project is a worldmap
   */
  inline bool is_worldmap() const
  {
    return StringUtil::has_suffix(get_level_filename(), ".stwm");
  }

  /**
   * Returns the filepath of the last edited level
   */
  const std::string& get_last_edited_level() const
  {
    return g_config->editor_last_edited_level;
  }

  /**
   * Sets the filepath of the last edited level
   * @param level filepath File path of the last edited level
   */
  void set_last_edited_level(const std::string& level)
  {
    g_config->editor_last_edited_level = level;
  }

  /**
   * Returns the currently edited sector
   */
  inline Sector* get_sector() { return m_sector; }

  /**
   * Sets the currently edited sector
   * @param sector The sector to edit
   */
  void set_sector(Sector* sector);

  /**
   * Adds a callback function that gets executed once a sector was set
   * @param callback Callback function to add.
   */
  void add_sector_set_callback(const std::function<void()>& callback)
  {
    m_on_sector_set_callbacks.push_back(callback);
  }

  /**
   * Loads the specified sector and sets some default settings for the sector
   * @param name The name of the sector to load (default: "main")
   */
  void load_sector(const std::string& name = DEFAULT_SECTOR_NAME);

  /**
   * Deletes the current sector
   */
  void delete_current_sector();

  /**
   * Deletes the specified sector
   * @param sector Sector to delete
   */
  void delete_sector(Sector *sector);

  /**
   * Returns the tileset of the current level
   * @return Returns the current level's tileset
   */
  inline TileSet* get_tileset() const { return m_tileset; }

  /**
   * Sets the tileset of the current level
   * and all tilemaps contained within.
   * @param tileset The tileset of the current level
   */
  inline void set_tileset(TileSet *tileset);

  /**
   * Reloads the tileset from the path specified in the level definition
   */
  void reload_tileset_from_level();

  /**
   * Adds a callback function that gets executed when the tileset was reloaded
   * @param callback Callback function to add.
   */
  void add_tileset_reloaded_callback(const std::function<void()>& callback)
  {
    m_on_tileset_reloaded_callbacks.push_back(callback);
  }

  /**
   * Sets the filename pointer of the particle system that is to be opened in the particle
   * editor
   */
  void set_particle_editor_filename(std::string* particle_editor_filename)
  {
    if (particle_editor_filename == nullptr || particle_editor_filename->empty())
    {
      m_particle_editor_filepath = "";
      return;
    }
    
    m_particle_editor_filepath = FileSystem::join("particles", *particle_editor_filename);
  }

  /**
   * Gets the filename of the particle system that is supposed to be edited with
   * the particle editor
   */
  const std::string get_particle_editor_filename() const
  {
    if (m_particle_editor_filepath.empty())
      return "";
    
    return FileSystem::basename(m_particle_editor_filepath);
  }

  /**
   * Gets the full filename including directory of the particle system that is
   * supposed to be edited with the particle editor
   * @return full filepath to particle system, or nullptr in case filename
   *         is not set.
   */
  const std::string& get_particle_editor_filepath() const
  {
    return m_particle_editor_filepath;
  }

  /**
   * Reactivates the editor project after testing a level
   */
  void reactivate();

  /**
   * Closes the current editor project
   */
  void close();

  /**
   * Resets the current editor project to default values
   * @param reset_world If `true`, the world will also be reset
   */
  void reset(bool reset_world = true);

  /**
   * Adds a callback function that gets executed once the project was reset
   * @param callback Callback function to add.
   */
  void add_reset_callback(const std::function<void()>& callback)
  {
    m_on_reset_callbacks.push_back(callback);
  }

  /**
   * Open the level directory with the current system's file explorer
   */
  void open_level_directory();

  /**
   * Saves the level under the specified filename
   * @param filename The filename to save the level under or empty string to save with default filename
   * @param set_as_current_filename If ""true"", the current project's filename gets overridden
   * @param post_save_callback callback function that gets executed once the file was saved
   * @param save_temp_level Specifies whether to save this level as a temporary level
   */
  bool save_level(const std::string& filename = "", bool set_as_current_filename = false,
                  const std::function<void ()>& post_save_callback = nullptr, bool save_temp_level = false);

  /**
   * Returns the filename for saving the level, setting a
   * default filename when the provided filename is empty
   * @param suggested_filename Suggested filename
   */
  std::string get_default_save_filename(const std::string &suggested_filename);

  /**
   * Triggers the `post_save_callback` function after a save
   */
  void trigger_post_save_callback();

  /**
   * Returns the autosave interval in seconds
   */
  float get_autosave_interval() const;

  /**
   * Adds the current value of `dt_sec` to the elapsed time
   * since last autosave and performs an autosave if necessary
   * @param dt_sec elapsed time since last tick
   */
  void check_autosave(float dt_sec);

  /**
   * Autosaves the current state of the currently edited level
   */
  void autosave();

  /**
   * Removes the autosave file for the current level
   */
  void remove_autosave_file();

  /**
   * Packages the current project into an installable SuperTux add-on ZIP file
   */
  void pack_addon();

  /** 
   * Checks whether the level can be saved and does not contain
   * obvious issues (currently: check if main sector and a spawn point
   * named "main" is present)
   * @param callback Function to execute in case the check succeeds
   */
  void check_save_prerequisites(const std::function<void ()>& callback) const;

  /**
   * Returns ""true"" when the current project contains unsaved changes
   */
  bool has_unsaved_changes() const;

  /**
   * Checks if the project contains unsaved changes.
   * @param action Callback function to execute once the file has been saved
   */
  void check_unsaved_changes(const std::function<void ()>& action);

  /**
   * Starts the current project in-game.
   * @param start_pos Tuple of sector name and spawn position to start the game at.
   * @return `true` if loading the project for test was successful, otherwise `false`.
   */
  bool test_project(const std::optional<std::pair<std::string, Vector>>& start_pos = std::nullopt);

  /**
   * Gets the current tileset's tile groups.
   */
  const std::vector<Tilegroup>& get_tile_groups() const
  {
    return m_tileset->get_tilegroups();
  }

private:
  std::unique_ptr<World> m_world;
  std::shared_ptr<Level> m_level;
  TileSet* m_tileset;
  Sector* m_sector;

  bool m_is_temp_level;
  std::string m_level_filename;
  std::string m_autosave_filename;
  std::vector<std::string> m_world_files_list;
  bool m_is_level_loaded;
  bool m_is_sector_set;
  float m_time_since_last_save;

  std::vector<std::function<void()>> m_post_save_callbacks;
  std::vector<std::function<void()>> m_on_level_set_callbacks;
  std::vector<std::function<void()>> m_on_sector_set_callbacks;
  std::vector<std::function<void()>> m_on_reset_callbacks;
  std::vector<std::function<void()>> m_on_tileset_reloaded_callbacks;

  std::string m_particle_editor_filepath;
};