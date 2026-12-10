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

#pragma once

#include "badguy/badguy.hpp"

class BubbleObject final : public BadGuy
{
public:
  BubbleObject(const ReaderMapping& reader);

  virtual void initialize() override;
  virtual void deactivate() override;
  virtual void draw(DrawingContext& context) override;
  virtual void active_update(float dt_sec) override;

  virtual ObjectSettings get_settings() override;
  virtual void after_editor_set() override;

  virtual HitResponse collision(MovingObject& other, const CollisionHit& hit) override;
  virtual void collision_solid(const CollisionHit& hit) override;
  virtual void collision_tile(uint32_t tile_attributes) override;
  virtual HitResponse collision_player(Player& player, const CollisionHit& hit) override;

  virtual void kill_fall() override;
  virtual std::string get_kill_sound() const override { return ""; }
  virtual bool is_flammable() const override { return false; }
  virtual bool is_freezable() const override { return false; }
  virtual bool is_portable() const override { return false; }
  virtual bool can_be_affected_by_wind() const override { return m_mode != BubbleMode::STATIONARY; }
  virtual void add_wind_velocity(const Vector& velocity, const Vector& end_speed) override;

  static std::string class_name() { return "bubble"; }
  virtual std::string get_class_name() const override { return class_name(); }
  static std::string display_name() { return _("Bubble"); }
  virtual std::string get_display_name() const override { return display_name(); }
  virtual GameObjectClasses get_class_types() const override { return BadGuy::get_class_types().add(typeid(BubbleObject)); }

protected:
  virtual std::vector<Direction> get_allowed_directions() const override { return {}; }

private:
  enum BubbleMode : int { ASCENDING, STATIONARY };

private:
  Vector update_standalone(float dt_sec);
  Vector update_dispensed(float dt_sec);
  void anchor_player(Player& player, float dt_sec);
  void release_player();
  void pop();

private:
  BubbleMode m_mode;
  Player* m_captured_player;
  float m_float_time;
  float m_shoot_elapsed;
  Vector m_shoot_velocity;
  Vector m_wind_velocity;
  Timer m_respawn_timer;
  Timer m_warp_timer;
  bool m_in_wind;
  bool m_is_popping;
  bool m_is_respawning;

private:
  BubbleObject(const BubbleObject&) = delete;
  BubbleObject& operator=(const BubbleObject&) = delete;
};
