//  SuperTux
//  Copyright (C) 2026 Tobias Markus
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

#include "interface/control_textbox.hpp"

class BrushesListItem;

class BrushesNameEditTextbox : public ControlTextbox
{
public:
  BrushesNameEditTextbox(BrushesListItem *parent);

  void on_blur() override;

  virtual int get_base_layer() const override { return LAYER_GUI + 10; }

private:
  BrushesListItem* m_parent;

private:
  BrushesNameEditTextbox(const BrushesNameEditTextbox&) = delete;
  BrushesNameEditTextbox& operator=(const BrushesNameEditTextbox&) = delete;
};
