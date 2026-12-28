//  SuperTux
//  Copyright (C) 2006 Matthias Braun <matze@braunis.de>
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

#include "supertux/game_session.hpp"

#include <cfloat>
#include <cmath>
#include <fmt/format.h>
#include <stdexcept>
#include <utility>

#include "audio/sound_manager.hpp"
#include "badguy/badguy.hpp"
#include "control/input_manager.hpp"
#include "editor/editor.hpp"
#include "gui/menu_manager.hpp"
#include "gui/mousecursor.hpp"
#include "math/vector.hpp"
#include "object/camera.hpp"
#include "object/endsequence_fireworks.hpp"
#include "object/endsequence_walk.hpp"
#include "object/level_time.hpp"
#include "object/music_object.hpp"
#include "object/player.hpp"
#include "object/spawnpoint.hpp"
#include "object/textscroller.hpp"
#include "object/tilemap.hpp"
#include "sdk/integration.hpp"
#include "squirrel/squirrel_virtual_machine.hpp"
#include "supertux/constants.hpp"
#include "supertux/debug.hpp"
#include "supertux/fadetoblack.hpp"
#include "supertux/gameconfig.hpp"
#ifdef ENABLE_LAN_COOP
#  include "supertux/lan_session.hpp"
#endif
#include "supertux/level.hpp"
#include "supertux/level_parser.hpp"
#include "supertux/levelintro.hpp"
#include "supertux/levelset_screen.hpp"
#include "supertux/menu/menu_storage.hpp"
#include "supertux/profile_manager.hpp"
#include "supertux/resources.hpp"
#include "supertux/savegame.hpp"
#include "supertux/screen_manager.hpp"
#include "supertux/sector.hpp"
#include "supertux/shrinkfade.hpp"
#include "util/file_system.hpp"
#include "video/compositor.hpp"
#include "video/drawing_context.hpp"
#include "video/surface.hpp"
#include "worldmap/worldmap.hpp"

static const float SAFE_TIME = 1.0f;
static const int SHRINKFADE_LAYER = LAYER_LIGHTMAP - 1;
static const float TELEPORT_FADE_TIME = 1.0f;
static const float TELEPORT_FADE_TIME_CIRCLE = 1.43f;
static const float TELEPORT_SPEEDUP = 3.18f;

GameSession::GameSession(Savegame* savegame, Statistics* statistics) :
  reset_button(false),
  reset_checkpoint_button(false),
  m_prevent_death(false),
  m_level(nullptr),
  m_level_storage(nullptr),
  m_statistics_backdrop(Surface::from_file("images/engine/menu/score-backdrop.png")),
  m_data_table(SquirrelVirtualMachine::current()->get_vm().findTable("Level").getOrCreateTable("data")),
  m_currentsector(nullptr),
  m_end_sequence(nullptr),
  m_game_pause(false),
  m_speed_before_pause(ScreenManager::current()->get_speed()),
  m_spawnpoints(),
  m_activated_checkpoint(),
  m_newsector(),
  m_newspawnpoint(),
  m_levelstream(nullptr),
  m_spawn_fade_type(ScreenFade::FadeType::NONE),
  m_spawn_fade_timer(),
  m_spawn_with_invincibility(false),
  m_best_level_statistics(statistics),
  m_savegame(savegame),
  m_tmp_playerstatus(0),
  m_play_time(0),
  m_levelintro_shown(false),
  m_skip_intro(false),
  m_coins_at_start(),
  m_boni_at_start(),
  m_pockets_at_start(),
  m_active(false),
  m_end_seq_started(false),
  m_pause_target_timer(false),
  m_current_cutscene_text(),
  m_endsequence_timer()
{
  set_start_point(DEFAULT_SECTOR_NAME, DEFAULT_SPAWNPOINT_NAME);

  m_boni_at_start.resize(InputManager::current()->get_num_users(), BONUS_NONE);
  m_pockets_at_start.resize(InputManager::current()->get_num_users(), BONUS_NONE);

  m_data_table.clear();
}


GameSession::GameSession(Level* level, Savegame* savegame, Statistics* statistics) :
  GameSession{savegame, statistics}
{
  m_level = level;
}

GameSession::GameSession(const std::string& levelfile_, Savegame& savegame, Statistics* statistics) :
  GameSession{&savegame, statistics}
{
  m_levelfile = levelfile_;
}

GameSession::GameSession(std::istream& istream_, Savegame* savegame, Statistics* statistics) :
  GameSession{savegame, statistics}
{
  m_levelstream = &istream_;
}

GameSession::~GameSession() = default;

void
GameSession::reset_level()
{
  for (const auto& p : m_currentsector->get_players())
  {
    try
    {
      p->set_bonus(m_boni_at_start.at(p->get_id()), false, false);
      p->get_status().add_item_to_pocket(m_pockets_at_start.at(p->get_id()), p);
    }
    catch(const std::out_of_range&)
    {
    }
  }

  if (m_savegame)
  {
    PlayerStatus& currentStatus = m_savegame->get_player_status();
    currentStatus.coins = m_coins_at_start;
    currentStatus.bonus = m_boni_at_start;
    currentStatus.m_item_pockets = m_pockets_at_start;
  }

  clear_respawn_points();
  m_activated_checkpoint = nullptr;
  m_pause_target_timer = false;
  m_spawn_with_invincibility = false;
  m_spawn_fade_timer.stop();

  m_data_table.clear();
}

void
GameSession::on_player_added(int id)
{
  PlayerStatus* player_status;
  if (m_savegame)
  {
  	player_status = &m_savegame->get_player_status();
  }
  else
  {
  	player_status = &m_tmp_playerstatus;
  }

  if (player_status->m_num_players <= id)
    player_status->add_player();


  // ID = 0 is impossible, so no need to write `(id == 0) ? "" : ...`
  auto& player = m_currentsector->add<Player>(*player_status, "Tux" + std::to_string(id + 1), id);

  player.multiplayer_prepare_spawn();
}

bool
GameSession::on_player_removed(int id)
{
  // Sectors in worldmaps have no Player's of that class
  if (!m_currentsector)
    return false;

  for (Player* player : m_currentsector->get_players())
  {
    if (player->get_id() == id)
    {
      player->remove_me();
      return true;
    }
  }
  return false;
}

#ifdef ENABLE_LAN_COOP
std::unique_ptr<GameSession>
GameSession::create_lan_level(const std::string& path)
{
  auto game = std::make_unique<GameSession>();
  game->m_lan_savegame = std::make_unique<Savegame>(ProfileManager::current()->get_current_profile(), "lan");
  game->m_savegame = game->m_lan_savegame.get();
  game->m_savegame->get_player_status().reset(1);
  game->m_savegame->clear_state_table();
  game->m_levelfile = path;
  game->skip_intro();
  game->restart_level();
  return game;
}

bool
GameSession::is_lan_level() const
{
  return is_lan_round() && m_currentsector;
}

bool
GameSession::has_lan_player(int id) const
{
  return id > 0 && static_cast<size_t>(id) <= m_lan_players.size() && m_lan_players[id - 1] != 0;
}

void
GameSession::update_lan_players()
{
  if (!is_lan_level())
    return;

  auto& network = lan::session();
  auto& status = m_savegame->get_player_status();
  bool removed = false;
  for (unsigned slot = 0; slot < m_lan_players.size(); ++slot)
  {
    const uint32_t generation = network.slot_generation(slot);
    const int id = static_cast<int>(slot) + 1;
    if (m_lan_players[slot] != 0 && m_lan_players[slot] != generation)
    {
      removed |= on_player_removed(id);
      m_lan_players[slot] = 0;
      if (id < status.m_num_players)
      {
        status.bonus[id] = BONUS_NONE;
        status.m_item_pockets[id] = BONUS_NONE;
      }
    }
  }
  if (removed)
    m_currentsector->flush_game_objects();

  bool any_guest = false;
  for (unsigned slot = 0; slot < m_lan_players.size(); ++slot)
    any_guest |= network.slot_generation(slot) != 0;
  if (!any_guest)
  {
    status.end_temporary_players();
    return;
  }

  if (m_game_pause || m_end_sequence ||
      m_currentsector->get_object_count<Player>([](const Player& player) { return player.is_active(); }) == 0)
    return;

  bool added = false;
  for (unsigned slot = 0; slot < m_lan_players.size(); ++slot)
  {
    const auto generation = network.slot_generation(slot);
    if (generation == 0 || m_lan_players[slot] != 0)
      continue;

    const int id = static_cast<int>(slot) + 1;
    status.begin_temporary_players();
    while (status.m_num_players <= id)
      status.add_player();
    status.bonus[id] = BONUS_NONE;
    status.m_item_pockets[id] = BONUS_NONE;
    if (m_boni_at_start.size() <= static_cast<size_t>(id))
    {
      m_boni_at_start.resize(id + 1, BONUS_NONE);
      m_pockets_at_start.resize(id + 1, BONUS_NONE);
    }
    m_boni_at_start[id] = BONUS_NONE;
    m_pockets_at_start[id] = BONUS_NONE;
    auto& player = m_currentsector->add<Player>(status, "Tux" + std::to_string(id + 1), id,
                                               network.controller(id));
    player.multiplayer_prepare_spawn(true);
    player.make_temporarily_safe(SAFE_TIME);
    m_lan_players[slot] = generation;
    added = true;
  }
  if (added)
    m_currentsector->flush_game_objects();
}

void
GameSession::remove_lan_players()
{
  if (!is_lan_level())
    return;

  bool changed = false;
  for (unsigned slot = 0; slot < m_lan_players.size(); ++slot)
  {
    if (m_lan_players[slot] != 0)
      changed |= on_player_removed(static_cast<int>(slot) + 1);
  }
  m_lan_players.fill(0);
  if (changed)
    m_currentsector->flush_game_objects();
  m_savegame->get_player_status().end_temporary_players();
}

bool
GameSession::update_lan_pause(const Controller& controller)
{
  if (m_game_pause)
    resume_from_pause();
  else if (controller.pressed_any(Control::ESCAPE, Control::START) && !MenuManager::instance().is_active())
  {
    if (m_level->m_is_in_cutscene && !m_level->m_skip_cutscene)
      m_lan_skip_requested = true;
    else if (!m_level->m_suppress_pause_menu && !m_end_sequence)
      toggle_pause();
  }
  return m_game_pause;
}

float
GameSession::lan_tick_duration(float duration) const
{
  return m_end_sequence && m_end_sequence->is_running() ? duration * 0.5f : duration;
}

bool
GameSession::take_lan_skip()
{
  return std::exchange(m_lan_skip_requested, false);
}

void
GameSession::skip_lan_cutscene()
{
  m_level->m_skip_cutscene = true;
}

void
GameSession::request_lan_exit()
{
  if (std::exchange(m_lan_exit_requested, true))
    return;

  MenuManager::instance().clear_menu_stack(true);
  ScreenManager::current()->set_speed(1.f);
  ScreenManager::current()->pop_screen();
  SoundManager::current()->stop_sounds();
}

std::uint64_t
GameSession::lan_fingerprint() const
{
  std::uint64_t hash = 14695981039346656037ull;
  const auto add = [&hash](std::uint32_t value) {
    for (unsigned byte = 0; byte < sizeof(value); ++byte)
    {
      hash ^= (value >> (byte * 8)) & 0xffu;
      hash *= 1099511628211ull;
    }
  };
  const auto add_vector = [&add](const Vector& vec) {
    for (float axis : {vec.x, vec.y})
    {
      const auto scaled = std::max(-8000000.f, std::min(axis, 8000000.f)) * 256.f;
      add(std::isfinite(axis) ? static_cast<std::uint32_t>(std::lround(scaled)) : 0x80000000u);
    }
  };

  for (unsigned char letter : m_currentsector->get_name())
    add(letter);
  add(m_savegame->get_player_status().coins);
  add(m_end_sequence != nullptr);
  for (const auto* player : m_currentsector->get_players())
  {
    add(player->get_id());
    add_vector(player->get_pos());
    add_vector(player->get_velocity());
    add(player->is_dead());
    add(player->is_dying());
    add(player->is_winning());
    add(player->get_bonus());
  }
  for (const auto& map : m_currentsector->get_objects_by_type<TileMap>())
  {
    if (!map.is_solid())
      continue;
    add_vector(map.get_offset());
    for (const auto tile : map.get_tiles())
      add(tile);
  }
  for (const auto& object : m_currentsector->get_objects())
  {
    if (const auto* enemy = dynamic_cast<const BadGuy*>(object.get()))
      add_vector(enemy->get_pos());
  }
  return hash == 0 ? 1 : hash;
}
#endif

void
GameSession::restart_level(bool after_death, bool preserve_music)
{
  if (m_savegame)
  {
    const PlayerStatus& currentStatus = m_savegame->get_player_status();
    m_coins_at_start = currentStatus.coins;
    m_boni_at_start = currentStatus.bonus;
    m_pockets_at_start = currentStatus.m_item_pockets;

    // Needed for the title screen apparently.
    if (m_currentsector)
    {
      try
      {
        for (const auto& p : m_currentsector->get_players())
        {
          p->set_bonus(m_boni_at_start.at(p->get_id()), false, false);
          m_boni_at_start[p->get_id()] = currentStatus.bonus[p->get_id()];

          p->get_status().add_item_to_pocket(m_pockets_at_start.at(p->get_id()), p);
          m_pockets_at_start[p->get_id()] = currentStatus.get_item_pocket(p);
        }
      }
      catch (const std::out_of_range&)
      {
      }
    }
  }

  m_game_pause   = false;
  m_end_sequence = nullptr;
  m_endsequence_timer.stop();
  m_spawn_with_invincibility = false;

#ifdef ENABLE_LAN_COOP
  if (!is_lan_round())
#endif
    InputManager::current()->reset();

  m_currentsector = nullptr;
#ifdef ENABLE_LAN_COOP
  m_lan_players.fill(0);
#endif

  try {
    if (FileSystem::dirname(m_levelfile) == "./") {
      m_levelfile = FileSystem::basename(m_levelfile);
    }

	// TODO: We currently storage the level as a stringstream, not ideal.
	// Level was passed as an argument (likely from the editor)
	// if (m_level == nullptr && !m_levelfile.empty())

	if (!m_levelstream)
      m_level_storage = LevelParser::from_file(m_levelfile, false, false);
	else
	{
	  m_levelstream->clear();
	  m_levelstream->seekg(0, std::ios::beg);
	  m_level_storage = LevelParser::from_stream(*m_levelstream, "", false, false);
	}

	m_level = m_level_storage.get();

    /* Determine the spawnpoint to spawn/respawn Tux to. */
    const GameSession::SpawnPoint* spawnpoint = nullptr;
    if (m_activated_checkpoint && reset_checkpoint_button) // Checkpoint is activated and respawn from it is requested.
    {
      reset_checkpoint_button = false;

      // Attempt to find the last checkpoint's spawnpoint.
      for (int i = static_cast<int>(m_spawnpoints.size()) - 1; i >= 0; i--)
      {
        if (m_spawnpoints.at(i).is_checkpoint) // Checkpoint found.
        {
          spawnpoint = &m_spawnpoints.at(i);

          // Remove any spawnpoints after the checkpoint one.
          if (i < static_cast<int>(m_spawnpoints.size()) - 1)
            m_spawnpoints.erase(m_spawnpoints.begin() + i + 1, m_spawnpoints.end());

          break;
        }
      }

      if (!spawnpoint) // Spawnpoint has not been found.
      {
        throw std::runtime_error("Cannot find the position of the last activated checkpoint.");
      }
    }
    else if (after_death && m_spawnpoints.size() > 1) // Respawn from the last respawn position, because Tux is respawning.
    {
      spawnpoint = &get_last_spawnpoint();
    }
    else // Respawn from the start position.
    {
      spawnpoint = &m_spawnpoints.front();

      m_play_time = 0; // Reset play time.
      m_data_table.clear();
    }

    /* Perform the respawn from the chosen spawnpoint. */
    // Load the spawn sector.
    m_currentsector = m_level->get_sector(spawnpoint->sector);
    if (!m_currentsector)
    {
      throw std::runtime_error(fmt::format("Couldn't find sector '{}' to spawn/respawn Tux.", spawnpoint->sector));
    }
    // Activate on either the spawnpoint (if set), or the spawn position.
    if (spawnpoint->spawnpoint.empty())
    {
      m_currentsector->activate(spawnpoint->position);
    }
    else
    {
      m_currentsector->activate(spawnpoint->spawnpoint);
    }
  }
  catch (std::exception& e) {
    throw std::runtime_error(std::string("Couldn't start level: ") + e.what());
	// ScreenManager::current()->pop_screen();
	//return (-1);
  }

#ifdef ENABLE_LAN_COOP
  if (is_lan_round())
    m_currentsector->get_players().at(0)->set_controller(&lan::session().controller(0));
#endif

  if (m_levelintro_shown && !m_skip_intro)
  {
    const Vector shrinkpos = get_fade_point();
    ScreenManager::current()->set_screen_fade(std::make_unique<ShrinkFade>(shrinkpos, TELEPORT_FADE_TIME_CIRCLE, SHRINKFADE_LAYER, ShrinkFade::FADEIN, true, TELEPORT_SPEEDUP));
  }

  if (!preserve_music)
  {
    auto& music_object = m_currentsector->get_singleton_by_type<MusicObject>();
    if (after_death == true)
    {
      music_object.resume_music();
    }
    else
    {
      SoundManager::current()->stop_music();
      music_object.play_music(LEVEL_MUSIC);
    }
  }

  auto level_times = m_currentsector->get_objects_by_type<LevelTime>();

  for(auto& level_time : level_times)
  {
    level_time.set_time(level_time.get_time() - m_play_time);
  }
}

void
GameSession::on_escape_press(bool force_quick_respawn)
{
  auto players = m_currentsector->get_players();

  int alive = m_currentsector->get_object_count<Player>([](const Player& p) {
    return p.is_alive();
  });

  if ((!alive && (m_play_time > 2.0f || force_quick_respawn)) || m_end_sequence)
  {
    // Let the timers run out, we fast-forward them to force past a sequence.
    if (m_end_sequence)
    {
      if (m_end_sequence->is_running())
      {
        m_end_sequence->stop();
      }
      else
      {
        m_endsequence_timer.start(FLT_EPSILON);
      }
    }

    for (auto* player : players)
      player->m_dying_timer.start(FLT_EPSILON);

    return;   // Don't let the player open the menu, when Tux is dying.
  }

  int textscrollers = m_currentsector->get_object_count<TextScroller>([](const TextScroller& ts) {
    return !ts.is_fading();
  });

  if (textscrollers) {
    return;
  }

  if (m_level->m_is_in_cutscene && !m_level->m_skip_cutscene)
  {
    m_level->m_skip_cutscene = true;
    return;
  }

  if (m_level->m_suppress_pause_menu && ScreenManager::current()->has_pending_fadeout())
    return;

  if (!m_level->m_suppress_pause_menu) {
    toggle_pause();
  } else {
    abort_level();
  }
}

Vector
GameSession::get_fade_point(const Vector& position) const
{
  Vector fade_point(0.0f, 0.0f);

  if (position.x != 0.0f && position.y != 0.0f)
  {
    fade_point = position;
  }
  else
  {
    if (m_level->m_is_in_cutscene || m_currentsector->get_camera().get_mode() == Camera::Mode::MANUAL)
    {
      fade_point = m_currentsector->get_camera().get_center();
    }
    else
    {
      // Get "middle" of all alive players
      Vector average_position(0.0f, 0.0f);
      size_t alive_players = 0U;

      for (const auto* player : m_currentsector->get_players())
      {
        if (player->is_alive())
        {
          average_position += player->get_bbox().get_middle();
          alive_players++;
        }
      }

      if (alive_players > 0U)
      {
        fade_point = average_position / alive_players;
      }
      else
      {
        fade_point = m_currentsector->get_camera().get_center();
      }
    }
  }

  const Camera& camera = m_currentsector->get_camera();

  return (fade_point - camera.get_translation()) * camera.get_current_scale();
}

void
GameSession::toggle_pause()
{
  // Pause.
  if (!m_game_pause && !MenuManager::instance().is_active())
  {
    m_speed_before_pause = ScreenManager::current()->get_speed();
    ScreenManager::current()->set_speed(0);
    MenuManager::instance().set_menu(MenuStorage::GAME_MENU);
    SoundManager::current()->pause_sounds();
    m_currentsector->stop_looping_sounds();
    SoundManager::current()->pause_music();
    m_game_pause = true;
    MouseCursor::current()->set_visible(true);
  }

  // Unpause is done in update() after the menu is processed.
}

void
GameSession::abort_level()
{
#ifdef ENABLE_LAN_COOP
  if (is_lan_round())
  {
    request_lan_exit();
    return;
  }
#endif
  MenuManager::instance().clear_menu_stack();
  ScreenManager::current()->pop_screen();

  for (const auto& p : m_currentsector->get_players())
  {
    try
    {
      p->set_bonus(m_boni_at_start.at(p->get_id()), false, false);
      p->get_status().add_item_to_pocket(m_pockets_at_start.at(p->get_id()), p);
    }
    catch(const std::out_of_range&)
    {
    }
  }

  if (m_savegame)
  {
    PlayerStatus& currentStatus = m_savegame->get_player_status();
    currentStatus.coins = m_coins_at_start;
  }
  SoundManager::current()->stop_sounds();
}

bool
GameSession::is_active() const
{
  return !m_game_pause && m_active && !(m_end_sequence && m_end_sequence->is_running());
}

void
GameSession::check_end_conditions()
{
  if (!m_currentsector)
  	return;
  bool all_dead = true;
  for (const auto* p : m_currentsector->get_players())
    if (!(all_dead &= p->is_dead()))
      break;

  bool all_dead_or_winning = true;
  for (const auto* p : m_currentsector->get_players())
    if (!(all_dead_or_winning &= (!p->is_active())))
      break;

  /* End of level? */
  if (m_endsequence_timer.check() || (all_dead_or_winning && m_end_sequence && m_endsequence_timer.get_period() > 0.f)) {
    m_endsequence_timer.stop();
    for (auto* p : m_currentsector->get_players())
      p->set_winning();
    start_sequence(nullptr, Sequence::SEQ_ENDSEQUENCE);
  } else if (m_end_sequence && m_end_sequence->is_done()) {
    finish(true);
  } else if (!m_end_sequence && all_dead) {
    restart_level(true);
  }
}

void
GameSession::draw(Compositor& compositor)
{
  auto& context = compositor.make_context();

  if (m_game_pause) {
    context.set_time_offset(0.0f);
  }

  m_currentsector->draw(context);
  drawstatus(context);

  if (m_game_pause)
    draw_pause(context);

  if (g_config->show_game_timer && !g_debug.hide_player_hud && !m_level->m_suppress_pause_menu)
    draw_timer(context);
}

void
GameSession::draw_pause(DrawingContext& context)
{
  context.color().draw_filled_rect(
    Rectf(context.get_rect()),
    Color(0.0f, 0.0f, 0.0f, 0.25f),
    LAYER_FOREGROUND1);
}

void
GameSession::setup()
{
  if (m_currentsector == nullptr)
    return;

  if (m_currentsector != Sector::current()) {
    m_currentsector->activate(m_currentsector->get_players()[0]->get_pos());
  }
  m_currentsector->get_singleton_by_type<MusicObject>().play_music(LEVEL_MUSIC);

  int total_stats_to_be_collected = m_level->m_stats.m_total_coins + m_level->m_stats.m_total_secrets;
  if ((!m_levelintro_shown) && (total_stats_to_be_collected > 0) && m_savegame && !m_skip_intro) {
    m_levelintro_shown = true;
    m_active = false;
    ScreenManager::current()->push_screen(std::make_unique<LevelIntro>(*m_level, m_best_level_statistics, m_savegame->get_player_status()));
    ScreenManager::current()->set_screen_fade(std::make_unique<FadeToBlack>(FadeToBlack::FADEIN, TELEPORT_FADE_TIME));
  }
  else
  {
    const Vector shrinkpos = get_fade_point();
    ScreenManager::current()->set_screen_fade(std::make_unique<ShrinkFade>(shrinkpos, TELEPORT_FADE_TIME_CIRCLE, SHRINKFADE_LAYER, ShrinkFade::FADEIN, true, TELEPORT_SPEEDUP));
  }
  m_skip_intro = false;

  m_end_seq_started = false;

  MouseCursor::current()->set_visible(false);
}

void
GameSession::leave()
{
#ifdef ENABLE_LAN_COOP
  if (is_lan_round())
  {
    remove_lan_players();
    lan::session().level_left(*this);
  }
#endif
  MouseCursor::current()->set_visible(true);
  m_data_table.clear();
}

void
GameSession::update(float dt_sec, const Controller& controller)
{
  // Set active flag.
  if (!m_active)
  {
    m_active = true;
  }
  // Handle controller.

  if (controller.pressed_any(Control::ESCAPE, Control::START))
  {
    on_escape_press(controller.hold(Control::LEFT)
      || controller.hold(Control::RIGHT));
  }

  if (controller.pressed(Control::CHEAT_MENU) &&
      (g_config->developer_mode || (Editor::current() && Editor::current()->is_testing_level()))
     )
  {
    if (!MenuManager::instance().is_active())
    {
      toggle_pause();
      MenuManager::instance().set_menu(MenuStorage::CHEAT_MENU);
    }
  }

  if (controller.pressed(Control::DEBUG_MENU) && g_config->developer_mode)
  {
    if (!MenuManager::instance().is_active())
    {
      toggle_pause();
      MenuManager::instance().set_menu(MenuStorage::DEBUG_MENU);
    }
  }

  // Animate the full-completion stats stuff - do this even when the game isn't paused (that's a
  // design choice, if you prefer it not to animate when paused, add `if (!m_game_pause)`).
  m_level->m_stats.update_timers(dt_sec);

#ifdef ENABLE_LAN_COOP
  update_lan_players();
#endif
  check_end_conditions();

  const auto& players = m_currentsector->get_players();

  // Respawning in new sector?
  if (!m_newsector.empty() && !m_newspawnpoint.empty() && (m_spawn_fade_timer.check() || m_spawn_fade_type == ScreenFade::FadeType::NONE)) {
    auto sector = m_level->get_sector(m_newsector);
    std::string current_music = m_currentsector->get_singleton_by_type<MusicObject>().get_music();
    if (sector == nullptr) {
      log_warning << "Sector '" << m_newsector << "' not found" << std::endl;
      sector = m_level->get_sector(m_spawnpoints.at(0).sector); // Assign start sector.
    }
    assert(m_currentsector != nullptr);
    m_currentsector->stop_looping_sounds();

    sector->activate(m_newspawnpoint);

    // Start the new sector's music only if it's different from the current one.
    if (current_music != sector->get_singleton_by_type<MusicObject>().get_music())
      sector->get_singleton_by_type<MusicObject>().play_music(LEVEL_MUSIC);

    m_currentsector = sector;
    m_currentsector->play_looping_sounds();

    switch (m_spawn_fade_type)
    {
      case ScreenFade::FadeType::FADE:
      {
        ScreenManager::current()->set_screen_fade(std::make_unique<FadeToBlack>(FadeToBlack::FADEIN, TELEPORT_FADE_TIME));
        break;
      }
      case ScreenFade::FadeType::CIRCLE:
      {
        const Vector spawn_point_position = sector->get_spawn_point_position(m_newspawnpoint);
        const Vector shrinkpos = get_fade_point(spawn_point_position);

        ScreenManager::current()->set_screen_fade(std::make_unique<ShrinkFade>(shrinkpos, TELEPORT_FADE_TIME_CIRCLE, SHRINKFADE_LAYER, ShrinkFade::FADEIN, true, TELEPORT_SPEEDUP));
        break;
      }
      default:
        break;
    }

    for (auto* p : players)
    {
      // Give back control to the player
      p->activate();

      if (m_spawn_with_invincibility)
      {
        // Reset velocity to avoid taking any movement from last sector to new one
        p->set_velocity(0.0f, 0.0f);

        // Make all players temporarily safe after spawning
        p->make_temporarily_safe(SAFE_TIME);
      }
    }

    m_newsector = "";
    m_newspawnpoint = "";
  }

  // Update the world state and all objects in the world.
  if (!m_game_pause) {
    assert(m_currentsector != nullptr);
    // Update the world.
    if (!m_end_sequence || !m_end_sequence->is_running()) {
      if (!m_level->m_is_in_cutscene && !m_pause_target_timer)
      {
        m_play_time += dt_sec;
        m_level->m_stats.finish(m_play_time);
      }

      for (Player* player : players)
      {
        if (player->is_active() && player->is_scripting_activated() &&
            player->get_controller().pressed(Control::ITEM) &&
			m_savegame &&
            m_savegame->get_player_status().m_item_pockets.size() > 0)
        {
          player->get_status().give_item_from_pocket(player);
        }
      }

      m_currentsector->update(dt_sec);

    } else {
      bool are_all_stopped = true;

      for (const auto& player : players)
      {
        if (!(m_end_sequence->is_tux_stopped(player->get_id())
            || player->get_ending_direction() == 0))
        {
          are_all_stopped = false;
          break;
        }
      }

      if (!are_all_stopped) {
        m_currentsector->update(dt_sec);
      } else {
        m_end_sequence->update(dt_sec);
      }
    }
  }

  if (m_currentsector == nullptr)
    return;

  // Update sounds.
  SoundManager::current()->set_listener_position(m_currentsector->get_camera().get_center());

  /* Handle music: */
  if (m_end_sequence)
    return;

  bool invincible_timer_started = false;
  float max_invincible_timer_left = 0.f;

  for (const auto* p : players)
  {
    invincible_timer_started |= (p->m_invincible_timer.started() && !p->is_winning());
    max_invincible_timer_left = std::max(max_invincible_timer_left, p->m_invincible_timer.get_timeleft());
  }

  auto& music_object = m_currentsector->get_singleton_by_type<MusicObject>();
  if (invincible_timer_started) {
    if (max_invincible_timer_left <= TUX_INVINCIBLE_TIME_WARNING) {
      if (music_object.get_music_type() != HERRING_WARNING_MUSIC)
        music_object.play_music(HERRING_WARNING_MUSIC);
    } else {
      if (music_object.get_music_type() != HERRING_MUSIC)
        music_object.play_music(HERRING_MUSIC);
    }
  } else if (music_object.get_music_type() != LEVEL_MUSIC) {
    music_object.play_music(LEVEL_MUSIC);
  }

  resume_from_pause();

  if (reset_button) {
    reset_button = false;
    reset_level();
    restart_level();
  } else if(reset_checkpoint_button) {
    for (auto* p : m_currentsector->get_players())
      p->kill(true);
  }
}

void
GameSession::resume_from_pause()
{
  if (!m_game_pause || MenuManager::instance().is_active())
    return;

  ScreenManager::current()->set_speed(m_speed_before_pause);
  SoundManager::current()->resume_music();
  SoundManager::current()->resume_sounds();
  assert(m_currentsector != nullptr);
  m_currentsector->play_looping_sounds();
  m_game_pause = false;
  MouseCursor::current()->set_visible(false);
}

IntegrationStatus
GameSession::get_status() const
{
  IntegrationStatus status;
  status.m_details.push_back(Editor::current() ? "Testing" : "Playing");
  if (!Editor::current() || !g_config->hide_editor_levelnames)
  {
    const std::string label = get_current_level().is_worldmap() ? "In worldmap: " : "In level: ";
    status.m_details.push_back(label + get_current_level().get_name());
  }
  return status;
}

void
GameSession::finish(bool win)
{
#ifdef ENABLE_LAN_COOP
  if (is_lan_round())
  {
    request_lan_exit();
    return;
  }
#endif
  if (m_end_seq_started)
    return;
  m_end_seq_started = true;

  using namespace worldmap;

  if (win) {
    if (WorldMapSector::current())
    {
      WorldMapSector::current()->finished_level(m_level);
    }

    if (LevelsetScreen::current())
    {
      LevelsetScreen::current()->finished_level(win);
    }
  }

  ScreenManager::current()->pop_screen();
}

void
GameSession::respawn(const std::string& sector, const std::string& spawnpoint)
{
  m_newsector = sector;
  m_newspawnpoint = spawnpoint;
  m_spawn_with_invincibility = false;
  m_spawn_fade_type = ScreenFade::FadeType::NONE;
}

void
GameSession::respawn_with_fade(const std::string& sector,
                               const std::string& spawnpoint,
                               const ScreenFade::FadeType fade_type,
                               const Vector& fade_point,
                               const bool make_invincible)
{
  respawn(sector, spawnpoint);

  m_spawn_fade_type = fade_type;
  m_spawn_with_invincibility = make_invincible;

  bool transition_takes_time = false;
  float transition_time;

  switch (m_spawn_fade_type)
  {
    case ScreenFade::FadeType::FADE:
    {
      transition_time = TELEPORT_FADE_TIME;
      ScreenManager::current()->set_screen_fade(std::make_unique<FadeToBlack>(FadeToBlack::FADEOUT, transition_time));
      transition_takes_time = true;
      break;
    }
    case ScreenFade::FadeType::CIRCLE:
    {
      const Vector shrinkpos = get_fade_point(fade_point);
      transition_time = TELEPORT_FADE_TIME_CIRCLE;
      ScreenManager::current()->set_screen_fade(std::make_unique<ShrinkFade>(shrinkpos, transition_time, SHRINKFADE_LAYER, ShrinkFade::FADEOUT, true, TELEPORT_SPEEDUP));
      transition_takes_time = true;
      break;
    }
    default:
      break;
  }

  if (transition_takes_time)
  {
    m_spawn_fade_timer.start(transition_time);

    // Make all players safe during the fadeout transition
    for (Player* player : m_currentsector->get_players())
    {
      player->make_temporarily_safe(transition_time);
    }
  }
}

void
GameSession::set_start_point(const std::string& sector,
                             const std::string& spawnpoint)
{
  if (!m_spawnpoints.empty()) m_spawnpoints.erase(m_spawnpoints.begin());
  m_spawnpoints.insert(m_spawnpoints.begin(), { sector, spawnpoint });
}

void
GameSession::set_start_pos(const std::string& sector, const Vector& pos)
{
  if (!m_spawnpoints.empty()) m_spawnpoints.erase(m_spawnpoints.begin());
  m_spawnpoints.insert(m_spawnpoints.begin(), { sector, pos });
}

void
GameSession::clear_respawn_points()
{
  // Delete all respawn points (all, other than the start one).
  if (m_spawnpoints.size() > 1)
    m_spawnpoints.erase(m_spawnpoints.begin() + 1, m_spawnpoints.end());
}

void
GameSession::set_checkpoint_pos(const std::string& sector, const Vector& pos)
{
  m_spawnpoints.push_back({ sector, pos, true });
  m_activated_checkpoint = &m_spawnpoints.back();
}

std::string
GameSession::get_working_directory() const
{
  return FileSystem::dirname(m_levelfile);
}

void
GameSession::start_sequence(Player* caller, Sequence seq, const SequenceData* data)
{
  // Handle special "stoptux" sequence.
  if (seq == SEQ_STOPTUX) {
    if (!m_end_sequence) {
      log_warning << "Final target reached without an active end sequence" << std::endl;
      start_sequence(caller, SEQ_ENDSEQUENCE);
    }

    if (m_end_sequence)
    {
      if (caller)
      {
        m_end_sequence->stop_tux(caller->get_id());
      }
      else
      {
        for (const auto* player : Sector::get().get_players())
          m_end_sequence->stop_tux(player->get_id());
      }
    }
    return;
  }

  if (caller)
    caller->set_winning();

  // Abort if a sequence is already playing.
  if (m_end_sequence && m_end_sequence->is_running())
    return;

  // Set the sequence to prepare it.
  if (!m_end_sequence) {
    std::unique_ptr<EndSequence> end_sequence;
    if (seq == SEQ_ENDSEQUENCE) {
      end_sequence = std::make_unique<EndSequenceWalk>();
    } else if (seq == SEQ_FIREWORKS) {
      end_sequence = std::make_unique<EndSequenceFireworks>();
    } else {
      log_warning << "Unknown sequence '" << static_cast<int>(seq) << "'. Ignoring." << std::endl;
      return;
    }

    m_end_sequence = static_cast<EndSequence*>(&m_currentsector->add_object(std::move(end_sequence)));
  }

  if (caller)
  {
    caller->set_ending_direction((caller->get_physic().get_velocity_x() < 0) ? -1 : 1);
    caller->set_controller(m_end_sequence->get_controller(caller->get_id()));
    caller->set_speedlimit(230); // MAX_WALK_XM
  }

  int remaining_players = get_current_sector().get_object_count<Player>([](const Player& p){
    return p.is_active();
  });

  // Don't play the prepared sequence if there are more players that are still playing.
  if (remaining_players > 0)
  {
    if (!m_endsequence_timer.started())
      m_endsequence_timer.start(10.f);

    return;
  }

  m_endsequence_timer.stop();

  if (const auto& worldmap_sector = worldmap::WorldMapSector::current())
  {
    if (data != nullptr)
    {
      if (!data->fade_tilemap.empty())
      {
        worldmap_sector->set_initial_fade_tilemap(data->fade_tilemap, data->fade_type);
      }
      if (!data->spawnpoint.empty())
      {
        worldmap_sector->get_worldmap().set_initial_spawnpoint(data->spawnpoint);
      }
    }
  }

  /* Slow down the game for end-sequence. */
  ScreenManager::current()->set_speed(0.5f);

  m_end_sequence->start();

  SoundManager::current()->play_music("music/misc/leveldone.ogg", false);
  for (auto* p : m_currentsector->get_players())
  {
    p->set_winning();
    p->set_controller(m_end_sequence->get_controller(p->get_id()));
    p->set_speedlimit(230); // MAX_WALK_XM.
  }

  // Stop all clocks.
  for (LevelTime& lt : m_currentsector->get_objects_by_type<LevelTime>())
  {
    lt.stop();
  }
}
void
GameSession::set_target_timer_paused(bool paused)
{
  m_pause_target_timer = paused;
  for (LevelTime& lt : m_currentsector->get_objects_by_type<LevelTime>())
  {
    if(paused)
      lt.stop();
    else
      lt.start();
  }
}

/* (Status): */
void
GameSession::drawstatus(DrawingContext& context)
{
  // Draw level stats while end_sequence is running.
  if (m_end_sequence && m_end_sequence->is_running()) {
    m_level->m_stats.draw_endseq_panel(context, m_best_level_statistics, m_statistics_backdrop, m_level->m_target_time);
  }

  m_level->m_stats.draw_ingame_stats(context, m_game_pause);
}

void
GameSession::draw_timer(DrawingContext& context) const
{
  int ms = static_cast<int>(m_play_time * 1000.f);

  const int h = ms / (1000 * 60 * 60);
  ms -= h * (1000 * 60 * 60);

  const int m = ms / (1000 * 60);
  ms -= m * (1000 * 60);

  const int s = ms / 1000;
  ms -= s * 1000;

  std::ostringstream out;
  out << std::setfill('0')
    << std::setw(2) << h << ':'
    << std::setw(2) << m << ':'
    << std::setw(2) << s << '.'
    << std::setw(3) << ms;

  context.color().draw_text(Resources::normal_bitmap_font, out.str(),
                            Vector(context.get_width() / 2
                                     + (m_currentsector->get_object_count<LevelTime>() > 0 ? context.get_width() * 0.10f : 0),
                                   20.f),
                            ALIGN_CENTER, LAYER_HUD);
}
