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

#include "editor/editor.hpp"
#include "editor/editor_camera.hpp"
#include "editor/editor_tile_converter.hpp"
#include "editor/layers/layers_widget.hpp"
#include "gui/dialog.hpp"
#include "object/camera.hpp"
#include "object/tilemap.hpp"
#include "physfs/ifile_stream.hpp"
#include "supertux/level.hpp"
#include "util/reader_document.hpp"
#include "util/reader_mapping.hpp"

using ConverterInfo = EditorTileConverter::ConverterInfo;

EditorTileConverter::EditorTileConverter() :
  m_converters(),
  m_has_deprecated_tiles()
{
  load_definitions();
}

void
EditorTileConverter::load_definitions(const std::string& filepath)
{
  m_converters.clear();

  try
  {
    auto doc = ReaderDocument::from_file(filepath);
    auto root = doc.get_root();
    if (root.get_name() != "supertux-converter-data")
      throw std::runtime_error("File is not a 'supertux-converters-data' file.");

    auto iter = root.get_mapping().get_iter();
    while (iter.next())
    {
      if (iter.get_key().empty())
        continue;

      ConverterInfo converter;

      auto mapping = iter.as_mapping();
      mapping.get("title", converter.title);
      mapping.get("author", converter.author);
      mapping.get("description", converter.description);

      m_converters.insert({ iter.get_key(), converter });
    }
  }
  catch (std::exception& err)
  {
    log_warning << "Cannot read converter data from '" << filepath << "': " << err.what() << std::endl;
  }
}

const ConverterInfo*
EditorTileConverter::get_tile_converter_info_for_file(const std::string& file_path) const
{
  std::string basename = FileSystem::basename(file_path);
  auto it = m_converters.find(basename);
  if (it == m_converters.end())
    return nullptr;

  return &(it->second);
}

void
EditorTileConverter::check_deprecated_tiles(bool initial_check)
{
  auto editor = Editor::current();
  auto editor_project = editor->get_project();
  auto level = editor_project->get_level();

  m_has_deprecated_tiles = false;

  for (const auto& sector : level->get_sectors())
  {
    for (auto& tilemap : sector->get_objects_by_type<TileMap>())
    {
      int idx = 0;
      for (const uint32_t& tile_id : tilemap.get_tiles())
      {
        if (editor_project->get_tileset()->get(tile_id).is_deprecated())
        {
          m_has_deprecated_tiles = true;

          if (initial_check)
          {
            auto callback = [&sector, &tilemap, idx, this]
            {
              // Focus on deprecated tile
              focus_on_tile(sector.get(), &tilemap, idx);
            };
            show_message(initial_check, callback);
            return;
          }
        }
        idx++;
      }
    }
  }

  show_message(initial_check);
}

void
EditorTileConverter::focus_on_tile(Sector* sector, TileMap* tilemap, int pos)
{
  if (sector == nullptr || tilemap == nullptr)
    return;

  auto editor = Editor::current();
  auto editor_project = editor->get_project();
  auto overlay_widget = editor->get_overlay_widget();
  auto layers_widget = editor->get_layers_widget();

  editor->set_editor_mode(Editor::EditorMode::TILE);
  editor_project->set_sector(sector);
  layers_widget->set_selected_layer(tilemap);

  const int width = tilemap->get_width();
  auto position = Vector(pos % width, pos / width);
  auto screen_position = overlay_widget->tp_to_sp(position);

  editor->get_camera()->center_on(screen_position);
}

void
EditorTileConverter::show_message(bool initial_check, const std::function<void ()>& callback)
{
  if (initial_check)
  {
    // No need to inform the user if we just loaded the level and everything is fine
    if (!has_deprecated_tiles())
      return;

    // Dialog shown when loading a level
    std::string message = _("This level contains deprecated tiles.\nIt is strongly recommended to replace all deprecated tiles\nto avoid loss of compatibility in future versions.");
    if (!g_config->editor_show_deprecated_tiles)
      message += "\n\n" + _("Tip: Turn on \"Show Deprecated Tiles\" from the level editor menu.");

    Dialog::show_message(message, false, false, callback);
  }
  else
  {
    // Dialog shown when calling this function from the menu
    if (has_deprecated_tiles())
    {
      const std::string present_message = _("Deprecated tiles are still present in the level.");
      if (g_config->editor_show_deprecated_tiles)
      {
        Dialog::show_message(present_message, false, false, callback);
      }
      else
      {
        Dialog::show_confirmation(present_message + "\n\n" + _("Do you want to show all deprecated tiles on active tilemaps?"), []() {
          g_config->editor_show_deprecated_tiles = true;
        });
      }
    }
    else
    {
      Dialog::show_message(_("There are no more deprecated tiles in the level!"));
    }
  }
}

void
EditorTileConverter::convert_tiles_by_file(const std::string& file)
{
  auto editor = Editor::current();
  auto level = editor->get_project()->get_level();

  std::unordered_map<int, int> tiles;

  try
  {
    IFileStream in(file);
    if (!in.good())
      throw std::runtime_error("Error opening file stream!");

    int a, b;
    std::string delimiter;
    while (in >> a >> delimiter >> b)
    {
      if (delimiter != "->")
        throw std::runtime_error("Expected '->' delimiter!");

      tiles[a] = b;
    }
  }
  catch (std::exception& err)
  {
    log_warning << "Couldn't parse conversion file '" << file << "': " << err.what() << std::endl;
    return;
  }

  for (const auto& sector : level->get_sectors())
  {
    for (auto& tilemap : sector->get_objects_by_type<TileMap>())
    {
      tilemap.save_state();
      // Can't use change_all(), if there's like `1 -> 2`and then
      // `2 -> 3`, it'll do a double replacement
      for (int x = 0; x < tilemap.get_width(); x++)
      {
        for (int y = 0; y < tilemap.get_height(); y++)
        {
          auto tile = tilemap.get_tile_id(x, y);
          try
          {
            tilemap.change(x, y, tiles.at(tile));
          }
          catch (std::out_of_range&)
          {
            // Expected for tiles that don't need to be replaced
          }
        }
      }
      tilemap.check_state();
    }
  }
}
