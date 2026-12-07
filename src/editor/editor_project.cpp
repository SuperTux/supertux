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

#include "editor/editor_project.hpp"

#include "editor/editor.hpp"
#include "gui/menu_manager.hpp"
#include "gui/dialog.hpp"
#include "gui/notification.hpp"
#include "object/camera.hpp"
#include "object/spawnpoint.hpp"
#include "physfs/util.hpp"
#include "supertux/constants.hpp"
#include "supertux/game_manager.hpp"
#include "supertux/levelset.hpp"
#include "supertux/menu/menu_storage.hpp"
#include "supertux/sector.hpp"
#include "supertux/sector_parser.hpp"
#include "supertux/tile_manager.hpp"
#include "util/file_system.hpp"
#include "util/reader_document.hpp"
#include "util/reader_mapping.hpp"
#include "util/string_util.hpp"
#include "util/writer.hpp"

#include "zip_manager.hpp"

#include <physfs.h>

EditorProject::EditorProject() :
  m_world(),
  m_level(),
  m_tileset(),
  m_sector(),
  m_is_temp_level(true),
  m_level_filename(),
  m_world_files_list(),
  m_autosave_filename(),
  m_is_level_loaded(),
  m_is_sector_set(),
  m_time_since_last_save(),
  m_post_save_callbacks(),
  m_on_level_set_callbacks(),
  m_on_sector_set_callbacks(),
  m_on_tileset_reloaded_callbacks(),
  m_on_reset_callbacks(),
  m_particle_editor_filepath()
{
}

void
EditorProject::setup()
{
  if (is_level_loaded())
  {
    return;
  }
#if 0
  if (AddonManager::current()->is_old_addon_enabled())
  {
    auto dialog = std::make_unique<Dialog>();
    dialog->set_text(_("Some obsolete add-ons are still active\nand might cause collisions with the default SuperTux structure.\nYou can still enable these add-ons in the menu.\nDisabling these add-ons will not delete your game progress."));
    dialog->clear_buttons();

    dialog->add_default_button(_("Disable add-ons"), [] {
      AddonManager::current()->disable_old_addons();
      MenuManager::instance().push_menu(MenuStorage::EDITOR_LEVELSET_SELECT_MENU);
    });

    dialog->add_button(_("Ignore (not advised)"), [] {
      MenuManager::instance().push_menu(MenuStorage::EDITOR_LEVELSET_SELECT_MENU);
    });

    dialog->add_button(_("Leave editor"), [this] {
      quit_request = true;
    });

    MenuManager::instance().set_dialog(std::move(dialog));
  }
  else
#endif

  load_initial_level();
}

void
EditorProject::load_initial_level()
{
  reset();

  try
  {
    if (g_config->editor_remember_last_level)
    {
      const auto& last_edited_level = get_last_edited_level();
      if (!last_edited_level.empty() && PHYSFS_exists(last_edited_level.c_str()))
      {
        auto last_level_directory = FileSystem::dirname(last_edited_level);
        auto last_level_filename = FileSystem::basename(last_edited_level);

        auto world = World::from_directory(last_level_directory);

        set_world(std::move(world));
        load_level_from_filename(last_level_filename);
        return;
      }
    }
    else if (!m_level_filename.empty())
    {
      set_level(LevelParser::from_file(m_level_filename, false, true));
    }
  }
  catch(const std::exception& e)
  {
    // Ignore errors, simply proceed to load the default level.
  }

  set_level(nullptr);
  set_last_edited_level("");
}

void
EditorProject::reactivate()
{
  m_is_level_loaded = true;
  m_level->reactivate();
  m_sector->activate(Vector(0, 0));
}

void
EditorProject::reset(bool reset_world)
{
  if (reset_world)
  {
    m_world.reset();
    m_world_files_list.clear();
  }

  m_is_level_loaded = false;
  m_is_sector_set = false;
  m_level.reset();
  m_level_filename.clear();
  m_sector = nullptr;

  for(const auto& callback : m_on_reset_callbacks)
  {
    callback();
  }
}

void
EditorProject::close()
{
  remove_autosave_file();

  if (m_world && !get_level_filename().empty() && g_config->editor_remember_last_level)
  {
    g_config->editor_last_edited_level = get_level_path();
  }

  reset();
}

std::unique_ptr<World>
EditorProject::create_empty_world()
{
  static const auto& TEMP_PROJECT_NAME = "__LEVEL_EDITOR__TEMP__";
  std::string world_description = "These are temporary levels created with the level editor";
  auto levels_directory = FileSystem::join("levels", TEMP_PROJECT_NAME);
  if (physfsutil::is_directory(levels_directory))
  {
    return World::from_directory(levels_directory);
  }

  auto world = World::create(TEMP_PROJECT_NAME, world_description);
  world->save();

  return world;
}

void
EditorProject::create_empty_project()
{
  set_world(create_empty_world());

  m_level = std::make_unique<Level>(false);
  m_level->m_name = "";
  m_level->m_license = LEVEL_DEFAULT_LICENSE;
  m_level->m_tileset = "images/tiles.strf";

  auto sector = SectorParser::from_nothing(*m_level);
  sector->set_name(DEFAULT_SECTOR_NAME);
  m_level->add_sector(std::move(sector));

  m_level->initialize();
  int level_number = 0;
  m_level_filename =
      physfsutil::get_first_nonexisting_filename(m_world->get_basedir(), "level", ".stl", false, &level_number);

  m_level->m_name = "Level " + std::to_string(level_number);
  m_is_level_loaded = true;

  m_is_temp_level = true;

  // Editor::current()->reload_level();
  g_config->editor_last_edited_level = "";
}

std::string
EditorProject::get_level_path() const
{
  auto world = get_world();
  auto level_file = get_level_filename();

  if (world == nullptr)
  {
    return level_file;
  }

  return FileSystem::join(world->get_basedir(), level_file);
}

std::unique_ptr<Level>
EditorProject::get_level_from_current_level_filename()
{
  std::unique_ptr<Level> level;
  ReaderMapping::s_translations_enabled = false;
  try
  {
    level = LevelParser::from_file(get_level_path(), is_worldmap(), true);
  }
  catch (const std::exception& err)
  {
    // In case the error was caused by the last edited level, say, not
    // existing/being invalid, let's clear it
    g_config->editor_last_edited_level = "";
    log_warning << "Error loading level '" << m_level_filename << "' in editor: " << err.what() << std::endl;
    throw err;
  }
  ReaderMapping::s_translations_enabled = true;

  return level;
}

void
EditorProject::set_level(std::unique_ptr<Level> level)
{
  if (level)
  {
    m_level = std::move(level);
    m_is_temp_level = false;
  }
  else
  {
    reset();
    create_empty_project();
  }

  update_world_files_list();

  m_tileset = TileManager::current()->get_tileset(m_level->get_tileset());

  m_is_level_loaded = true;

  for (const auto &callback : m_on_level_set_callbacks)
  {
    callback();
  }

  load_sector(DEFAULT_SECTOR_NAME);
}

void
EditorProject::load_level_from_filename(const std::string& level_filename)
{
  m_level_filename = level_filename;

  try
  {
    auto level = get_level_from_current_level_filename();
    set_level(std::move(level));
    reload_level();
  }
  catch(const std::exception& e)
  {
    set_level(nullptr);
  }
}

bool
EditorProject::save_level(const std::string& filename, bool set_as_current_filename,
                          const std::function<void ()>& post_save_callback, bool save_temp_level)
{
  if (post_save_callback)
  {
    m_post_save_callbacks.push_back(post_save_callback);
  }

  if (m_is_temp_level && !save_temp_level)
  {
    MenuManager::instance().set_menu(MenuStorage::EDITOR_TEMP_SAVE_MENU);
    return false;
  }

  if (m_is_temp_level)
  {
    m_is_temp_level = false;
    // Implied
    set_as_current_filename = true;
  }

  auto file = get_default_save_filename(filename);
  auto filepath = FileSystem::join(get_level_directory(), file);

  if (set_as_current_filename)
    m_level_filename = file;

  for (const auto& sector : m_level->get_sectors())
  {
    sector->on_editor_save();
  }

  m_level->save(filepath);
  m_time_since_last_save = 0.f;
  remove_autosave_file();

  auto notif = std::make_unique<Notification>("save_level_notif", 3.f);
  notif->set_text(is_worldmap() ? _("Worldmap saved!") : ("Level saved!"));
  MenuManager::instance().set_notification(std::move(notif));

  trigger_post_save_callback();
  return true;
}

std::string
EditorProject::get_default_save_filename(const std::string &suggested_filename)
{
  if (!suggested_filename.empty())
    return suggested_filename;
  
  if (!m_level_filename.empty())
    return m_level_filename;
  
  return physfsutil::get_first_nonexisting_filename(get_level_directory(), "level", ".stl");
}

void
EditorProject::trigger_post_save_callback()
{
  for (const auto& callback : m_post_save_callbacks)
  {
    callback();
  }

  m_post_save_callbacks.clear();
}

void
EditorProject::reload_level()
{
  // Autosave files : Once the level is loaded, make sure
  // to use the regular file.
  m_level_filename = get_level_filename_from_autosave(m_level_filename);
  m_autosave_filename = FileSystem::join(get_level_directory(),
                                          get_autosave_from_level_filename(m_level_filename));

  for(const auto& callback : m_on_reset_callbacks)
  {
    callback();
  }
}

void
EditorProject::update_world_files_list()
{
  m_world_files_list.clear();

  auto world = get_world();
  auto basedir = world->get_basedir();

  auto enumerate_callback = [this](const auto &file)
  {
    m_world_files_list.push_back(file);
    return false;
  };

  physfsutil::enumerate_files_alphabetical(basedir, enumerate_callback);
}

const std::vector<std::string>&
EditorProject::get_world_files_list() const
{
  return m_world_files_list;
}

float
EditorProject::get_autosave_interval() const
{
  return static_cast<float>(std::max(g_config->editor_autosave_frequency, 1)) * 60.f;
}

void
EditorProject::check_autosave(float dt_sec)
{
  if (!m_level || m_is_temp_level)
  {
    m_time_since_last_save = 0.f;
    return;
  }

  // Auto-save (interval).
  m_time_since_last_save += dt_sec;

  if (m_time_since_last_save < get_autosave_interval())
    return;

  autosave();
}

void
EditorProject::autosave()
{
  m_time_since_last_save = 0.f;
  std::string directory = get_level_directory();
  std::string backup_filename = get_autosave_from_level_filename(m_level_filename);

  // Set the test level file even though we're not testing, so that
  // if the user quits the editor without ever testing, it'll delete
  // the autosave file anyways.
  m_autosave_filename = FileSystem::join(directory, backup_filename);

  try
  {
    m_level->save(m_autosave_filename);
  }
  catch(const std::exception& e)
  {
    log_warning << "Couldn't autosave: " << e.what() << '\n';
  }
}

void
EditorProject::remove_autosave_file()
{
  if (m_is_temp_level)
    return;

  // Clear the auto-save file.
  if (!m_autosave_filename.empty())
  {
    // Try to remove the test level using the PhysFS file system
    if (physfsutil::remove(m_autosave_filename) != 0)
    {
      // This file is not inside any PhysFS mounts,
      // try to remove this using normal file system
      // methods.
      FileSystem::remove(m_autosave_filename);
    }
  }
}

std::string
EditorProject::get_level_directory() const
{
  auto world = m_world.get();
  if (world == nullptr)
  {
    auto directory = FileSystem::dirname(m_level_filename);
    world = World::from_directory(directory).get();
  }

  std::string basedir = world->get_basedir();

  if (basedir == "./")
  {
    basedir = PHYSFS_getRealDir(m_level_filename.c_str());
  }

  return basedir;
}

std::unique_ptr<Levelset>
EditorProject::get_world_levelset(bool parse_level_names)
{
  return std::make_unique<Levelset>(get_level_directory(), /* recursively = */ true, parse_level_names);
}

std::unique_ptr<Levelset>
EditorProject::get_world_levelset(World* world, bool parse_level_names)
{
  return std::make_unique<Levelset>(world->get_basedir(), /* recursively = */ true, parse_level_names);
}

void
EditorProject::open_level_directory()
{
  if (m_is_temp_level)
    return;

  m_level->save(get_level_path());
  auto path = FileSystem::join(PHYSFS_getWriteDir(), get_level_directory());
  FileSystem::open_path(path);
}

void
EditorProject::set_sector(Sector* sector)
{
  m_is_sector_set = false;
  m_sector = sector;
  m_sector->activate(DEFAULT_SPAWNPOINT_NAME);

  { // Initialize badguy sprites and perform other GameObject related tasks.
    BIND_SECTOR(*m_sector);
    for(auto& object : m_sector->get_objects()) {
      object->after_editor_set();
    }
  }

  for(const auto& callback : m_on_sector_set_callbacks)
  {
    callback();
  }
  m_is_sector_set = true;
}

void
EditorProject::load_sector(const std::string& name)
{
  if (m_level->get_sector_count() == 0)
  {
    return;
  }

  // First pass: Load sector with specified name.
  auto sector = m_level->get_sector(name);

  // Second pass: Sector with the specified name does not exist.
  // Load first sector available
  if (sector == nullptr)
  {
    sector = m_level->get_sector(0);
  }

  sector->set_undo_stack_size(g_config->editor_undo_stack_size);
  sector->toggle_undo_tracking(g_config->editor_undo_tracking);
  
  sector->get_camera().set_mode(Camera::Mode::FREE);

  set_sector(sector);
}

void
EditorProject::delete_current_sector()
{
  delete_sector(get_sector());
}

void
EditorProject::delete_sector(Sector* sector)
{
  if(sector == nullptr)
  {
    return;
  }

  auto level = get_level();
  auto& sectors = level->m_sectors;

  if (sectors.size() <= 1) {
    log_fatal << "Deleting the last sector is not allowed." << std::endl;
  }

  for (auto i = sectors.begin(); i != sectors.end(); ++i) {
    if (i->get() == sector) {
      sectors.erase(i);
      break;
    }
  }

  set_sector(sectors.front().get());
}

void
EditorProject::reload_tileset_from_level()
{
  auto tileset_path = get_level()->get_tileset();
  auto tileset = TileManager::current()->get_tileset(tileset_path);

  set_tileset(tileset);

  for(const auto& callback : m_on_tileset_reloaded_callbacks)
  {
    callback();
  }
}

void
EditorProject::set_tileset(TileSet *tileset)
{
  m_tileset = tileset;

  auto level = get_level();
  for (const auto& sector : level->get_sectors())
  {
    for (auto& tilemap : sector->get_objects_by_type<TileMap>())
    {
      tilemap.set_tileset(tileset);
    }
  }
}

bool
EditorProject::test_project(const std::optional<std::pair<std::string, Vector>>& start_pos)
{
  auto current_world = m_world.get();
  auto game_manager = GameManager::current();

  if ((m_level && !current_world) || m_level_filename == "")
  {
    game_manager->start_level(m_level.get(), start_pos, true);
    return true;
  }

  autosave();

  // This is jank to get an owned World pointer, GameManager/World
  // could probably need a refactor to handle this better.
  if (!current_world)
  {
    std::string directory = get_level_directory();
    auto world = World::from_directory(directory);
    current_world = world.get();
  }

  if (m_level->is_worldmap())
  {
    return game_manager->start_worldmap(*current_world, m_autosave_filename, start_pos);
  }

  // TODO: After LevelSetScreen is removed, this should return a boolean indicating whether load was successful.
  //       If not, call reactivate().
  std::string backup_filename = get_autosave_from_level_filename(m_level_filename);
  game_manager->start_level(*current_world, backup_filename, start_pos, true);
  return true;
}

void
EditorProject::check_save_prerequisites(const std::function<void ()>& callback) const
{
  if (m_level->is_worldmap())
  {
    callback();
    return;
  }

  bool sector_valid = false, spawnpoint_valid = false;
  for (const auto& sector : m_level->get_sectors())
  {
    if (sector->get_name() == DEFAULT_SECTOR_NAME)
    {
      sector_valid = true;
      if (sector->get_spawn_point(DEFAULT_SPAWNPOINT_NAME))
      {
        spawnpoint_valid = true;
        break;
      }
    }
  }

  if(sector_valid && spawnpoint_valid)
  {
    callback();
    return;
  }

  if (!sector_valid)
  {
    /*
    l10n: When translating this message, please keep "main" untranslated (the game expects the name of the sector to be "main").
    */
    Dialog::show_message(_("Couldn't find a sector with the name \"main\".\nPlease change the name of the sector where\nyou'd like the player to start to \"main\""));
  }
  else if (!spawnpoint_valid)
  {
    /*
    l10n: When translating this message, please keep "main" untranslated (the game expects the name of the spawnpoint to be "main").
    */
    Dialog::show_message(_("Couldn't find a spawnpoint with the name \"main\".\nPlease change the name of the spawnpoint where\nyou'd like the player to start to \"main\""));
  }
}

bool
EditorProject::has_unsaved_changes() const
{
  if (!g_config->editor_undo_tracking)
  {
    // If editor undo tracking is disabled,
    // assume by default that it was modified
    return true;
  }

  auto level = get_level();
  for (const auto& sector : level->get_sectors())
  {
    if (sector->has_object_changes())
    {
      return true;
    }
  }
  
  return false;
}

void
EditorProject::check_unsaved_changes(const std::function<void ()>& action)
{
  if (!m_is_level_loaded || !has_unsaved_changes())
  {
    action();
    return;
  }

  auto editor = Editor::current();
  editor->set_enabled(false);
  auto dialog = std::make_unique<Dialog>();
  if (m_is_temp_level)
    dialog->set_text( is_worldmap() ?
      _("This worldmap hasn't been saved yet. Do you want to save it instead?") :
      _("This level hasn't been saved yet. Do you want to save it instead?"));
  else
    dialog->set_text(g_config->editor_undo_tracking ?
      is_worldmap() ? _("This worldmap contains unsaved changes, do you want to save?") : 
                      _("This level contains unsaved changes, do you want to save?") :
      is_worldmap() ? _("This worldmap may contain unsaved changes, do you want to save?") : 
                      _("This level may contain unsaved changes, do you want to save?"));
    dialog->add_default_button(_("Yes"), [this, action, editor] {
      check_save_prerequisites([this, action, editor] {
        save_level("", false, action, m_is_temp_level);
        editor->set_enabled(true);
      });
  });

  dialog->add_button(_("No"), [action, editor] {
    action();
    editor->set_enabled(true);
  });

  dialog->add_button(_("Cancel"), [action, editor] {
    action();
    editor->set_enabled(true);
  });

  MenuManager::instance().set_dialog(std::move(dialog));
}

void
EditorProject::pack_addon()
{
  const auto& basedir = get_world()->get_basedir();
  auto id = FileSystem::basename(basedir);
  auto output_file_path = FileSystem::join(PHYSFS_getWriteDir(), "addons/" + id + ".zip");

  int version = 0;
  if (PHYSFS_exists(output_file_path.c_str()))
  {
    try
    {
      Partio::ZipFileReader zipold(output_file_path);
      auto info_file = zipold.Get_File(id + ".nfo");
      if (info_file)
      {
        auto info_stream = ReaderDocument::from_stream(*info_file);
        auto a = info_stream.get_root().get_mapping();
        a.get("version", version);
      }
    }
    catch(const std::exception& e)
    {
      log_warning << e.what() << std::endl;
    }
  }
  version++;

  Partio::ZipFileWriter zip(output_file_path);
  physfsutil::enumerate_files_recurse(basedir,
    [&zip](const std::string& full_path)
    {
      auto os = zip.Add_File(full_path);
      *os << std::ifstream(FileSystem::join(PHYSFS_getWriteDir(), full_path)).rdbuf();
      return false;
    });

  std::stringstream ss;
  Writer info(ss);

  info.start_list("supertux-addoninfo");
  {
    info.write("id", id);
    info.write("version", version);
    info.write("type", get_world()->get_type());

    info.write("title", get_world()->get_title());
    info.write("author", get_level()->get_author());
    info.write("license", get_level()->get_license());
  }
  info.end_list("supertux-addoninfo");

  *zip.Add_File(id + ".nfo") << ss.rdbuf();
}