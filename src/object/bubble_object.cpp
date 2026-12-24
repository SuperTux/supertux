//  SuperTux
//  Copyright (C) 2026 bruhmoent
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

#include "object/bubble_object.hpp"

#include <cmath>

#include "audio/sound_manager.hpp"
#include "badguy/dispenser.hpp"
#include "editor/editor.hpp"
#include "object/player.hpp"
#include "sprite/sprite.hpp"
#include "supertux/tile.hpp"
#include "util/reader_mapping.hpp"

constexpr float ASCEND_SPEED = 40.0f;
constexpr float OSCILLATION_FREQUENCY = 0.1f;
constexpr float OSCILLATION_AMPLITUDE = 5.0f;
constexpr float SHOOT_SPEED = 320.0f;
constexpr float DROPPER_SHOOT_SPEED = 800.0f;
constexpr float DROPPER_SPAWN_OFFSET = 4.0f;
constexpr float SHOOT_DECAY_DURATION = 0.6f;
constexpr float SHOOT_DECAY_RATE = 5.0f;
constexpr float WIND_DECAY_RATE = 2.0f;
constexpr float ANCHOR_SMOOTHING = 12.0f;
constexpr float SMALL_TUX_ANCHOR_OFFSET_Y = 6.0f;
constexpr float RESPAWN_TIME = 2.0f;
constexpr float STATIONARY_FLOAT_SPEED = 1.7f;
constexpr float STATIONARY_FLOAT_AMPLITUDE = 3.0f;
constexpr float WARP_DURATION = 0.5f;
constexpr float WARP_FREQUENCY = 25.0f;
constexpr float WARP_AMPLITUDE = 0.18f;

BubbleObject::BubbleObject(const ReaderMapping& reader) :
  BadGuy(reader, "images/objects/bubble/bubble.sprite", LAYER_OBJECTS + 2),
  m_mode(BubbleMode::ASCENDING),
  m_captured_player(nullptr),
  m_float_time(0.0f),
  m_shoot_elapsed(0.0f),
  m_shoot_velocity(0.0f, 0.0f),
  m_wind_velocity(0.0f, 0.0f),
  m_respawn_timer(),
  m_warp_timer(),
  m_in_wind(false),
  m_is_popping(false),
  m_is_respawning(false)
{
  std::string mode_str;
  if (reader.get("mode", mode_str) && mode_str == "stationary")
    m_mode = BubbleMode::STATIONARY;

  m_physic.enable_gravity(false);
  set_group(COLGROUP_MOVING);
  m_can_glint = false;
  m_sprite->set_animation_loops(1);
  if (Editor::is_active())
    m_sprite->stop_animation();
  SoundManager::current()->preload("sounds/pop_bubble.ogg");
}

void
BubbleObject::initialize()
{
  if (get_parent_dispenser() != nullptr)
  {
    if (get_parent_dispenser()->get_type() == Dispenser::DROPPER)
    {
      set_pos(get_pos() + Vector(0.0f, DROPPER_SPAWN_OFFSET));
      m_shoot_velocity = Vector(0.0f, DROPPER_SHOOT_SPEED);
    }
    else if (get_parent_dispenser()->get_type() == Dispenser::CANNON)
    {
      m_shoot_velocity = Vector((m_dir == Direction::RIGHT) ? SHOOT_SPEED : -SHOOT_SPEED, 0.0f);
    }
  }
  else
  {
    m_sprite->stop_animation();
  }
}

void
BubbleObject::deactivate()
{
  release_player();
  m_warp_timer.stop();

  if (get_parent_dispenser() != nullptr)
  {
    run_dead_script();
    remove_me();
  }
}

void
BubbleObject::draw(DrawingContext& context)
{
  if (m_is_respawning)
    return;

  if (m_warp_timer.started())
  {
    const float wave = std::sin(m_warp_timer.get_timegone() * WARP_FREQUENCY) * WARP_AMPLITUDE * (1.0f - m_warp_timer.get_progress());
    const float width = static_cast<float>(m_sprite->get_width());
    const float height = static_cast<float>(m_sprite->get_height());
    const Vector center = m_col.m_bbox.get_middle() + context.get_time_offset() * m_physic.get_velocity();
    const Rectf dest_rect = Rectf::from_center(center, Sizef(width * (1.0f + wave), height * (1.0f - wave)));
    m_sprite->draw_scaled(context.color(), dest_rect, m_layer, m_flip);
    return;
  }

  BadGuy::draw(context);
}

ObjectSettings
BubbleObject::get_settings()
{
  ObjectSettings result = BadGuy::get_settings();
  result.add_enum(_("Mode"), reinterpret_cast<int*>(&m_mode),
                  { _("Ascending"), _("Stationary") },
                  { "ascending", "stationary" },
                  static_cast<int>(BubbleMode::ASCENDING), "mode");
  result.reorder({ "mode", "sprite", "z-pos", "x", "y" });
  return result;
}

void
BubbleObject::after_editor_set()
{
  BadGuy::after_editor_set();
  m_sprite->stop_animation();
}

void
BubbleObject::active_update(float dt_sec)
{
  if (m_is_respawning)
  {
    if (!m_respawn_timer.check())
      return;

    m_is_respawning = false;
    m_float_time = 0.0f;
    set_pos(m_start_position);
    set_group(COLGROUP_MOVING);
    set_action("default", 1);
    return;
  }

  if (m_is_popping)
  {
    if (!m_sprite->animation_done())
      return;

    if (m_mode == BubbleMode::STATIONARY)
    {
      m_is_popping = false;
      m_is_respawning = true;
      m_respawn_timer.start(RESPAWN_TIME);
    }
    else
    {
      run_dead_script();
      remove_me();
    }
    return;
  }

  if (get_bbox().get_bottom() < 0.0f)
  {
    pop();
    return;
  }

  if (m_captured_player && (!m_captured_player->is_valid() || !m_captured_player->is_in_bubble()))
  {
    pop();
    return;
  }

  if (!m_in_wind && m_wind_velocity != Vector(0.0f, 0.0f))
  {
    m_wind_velocity *= std::exp(-WIND_DECAY_RATE * dt_sec);
    if (std::abs(m_wind_velocity.x) < 1.0f)
      m_wind_velocity.x = 0.0f;
    if (std::abs(m_wind_velocity.y) < 1.0f)
      m_wind_velocity.y = 0.0f;
  }
  m_in_wind = false;

  const Vector base_velocity = (get_parent_dispenser() != nullptr) ? update_dispensed(dt_sec) : update_standalone(dt_sec);
  m_physic.set_velocity(base_velocity + m_wind_velocity);
  BadGuy::active_update(dt_sec);

  if (m_captured_player)
    anchor_player(*m_captured_player, dt_sec);
}

Vector
BubbleObject::update_standalone(float dt_sec)
{
  if (m_mode == BubbleMode::STATIONARY)
  {
    m_float_time += dt_sec;
    const float target_y = m_start_position.y + std::sin(m_float_time * STATIONARY_FLOAT_SPEED) * STATIONARY_FLOAT_AMPLITUDE;
    return Vector(0.0f, (target_y - get_pos().y) / dt_sec);
  }

  return Vector(std::sin(get_pos().y * OSCILLATION_FREQUENCY) * OSCILLATION_AMPLITUDE,
                -ASCEND_SPEED);
}

Vector
BubbleObject::update_dispensed(float dt_sec)
{
  Vector velocity(std::sin(get_pos().y * OSCILLATION_FREQUENCY) * OSCILLATION_AMPLITUDE,
                  -ASCEND_SPEED);

  if (m_shoot_elapsed < SHOOT_DECAY_DURATION)
  {
    m_shoot_elapsed += dt_sec;
    const float decay = std::exp(-SHOOT_DECAY_RATE * m_shoot_elapsed);
    velocity += m_shoot_velocity * decay;
  }

  return velocity;
}

void
BubbleObject::anchor_player(Player& player, float dt_sec)
{
  const Vector offset(0.0f, player.is_big() ? 0.0f : SMALL_TUX_ANCHOR_OFFSET_Y);
  const Vector delta = (m_col.m_bbox.get_middle() + offset) - player.get_bbox().get_middle();
  const float t = 1.0f - std::exp(-ANCHOR_SMOOTHING * dt_sec);
  player.get_collision_object()->set_movement(m_col.get_movement() + delta * t);
}

HitResponse
BubbleObject::collision(MovingObject& other, const CollisionHit& hit)
{
  if (m_is_popping)
    return ABORT_MOVE;

  auto* player = dynamic_cast<Player*>(&other);
  if (player)
    return collision_player(*player, hit);

  auto* badguy = dynamic_cast<BadGuy*>(&other);
  if (badguy && badguy->is_active() && !dynamic_cast<BubbleObject*>(badguy))
    pop();

  return ABORT_MOVE;
}

HitResponse
BubbleObject::collision_player(Player& player, const CollisionHit& /*hit*/)
{
  if (m_captured_player || !m_sprite->animation_done() || player.is_in_bubble())
    return ABORT_MOVE;

  m_captured_player = &player;
  player.set_in_bubble(true);
  m_warp_timer.start(WARP_DURATION);
  return ABORT_MOVE;
}

void
BubbleObject::collision_solid(const CollisionHit& /*hit*/)
{
  pop();
}

void
BubbleObject::collision_tile(uint32_t tile_attributes)
{
  if (tile_attributes & Tile::HURTS)
  {
    pop();
    return;
  }

  if (tile_attributes & Tile::WATER)
    m_in_water = true;
}

void
BubbleObject::kill_fall()
{
  pop();
}

void
BubbleObject::release_player()
{
  if (!m_captured_player)
    return;

  m_captured_player->set_in_bubble(false);
  m_captured_player = nullptr;
}

void
BubbleObject::add_wind_velocity(const Vector& velocity, const Vector& end_speed)
{
  m_in_wind = true;
  if (end_speed.x > 0.0f && m_wind_velocity.x < end_speed.x)
    m_wind_velocity.x = std::min(m_wind_velocity.x + velocity.x, end_speed.x);
  if (end_speed.x < 0.0f && m_wind_velocity.x > end_speed.x)
    m_wind_velocity.x = std::max(m_wind_velocity.x + velocity.x, end_speed.x);
  if (end_speed.y > 0.0f && m_wind_velocity.y < end_speed.y)
    m_wind_velocity.y = std::min(m_wind_velocity.y + velocity.y, end_speed.y);
  if (end_speed.y < 0.0f && m_wind_velocity.y > end_speed.y)
    m_wind_velocity.y = std::max(m_wind_velocity.y + velocity.y, end_speed.y);
}

void
BubbleObject::pop()
{
  if (m_is_popping || m_is_respawning)
    return;

  m_is_popping = true;
  m_warp_timer.stop();
  release_player();

  set_group(COLGROUP_DISABLED);
  m_wind_velocity = Vector(0.0f, 0.0f);
  m_physic.set_velocity(0.0f, 0.0f);
  SoundManager::current()->play("sounds/pop_bubble.ogg", get_pos());
  set_action("pop", 1);
}
