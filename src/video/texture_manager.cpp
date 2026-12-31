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

#include "video/texture_manager.hpp"

#include <SDL3_image/SDL_image.h>
#include <assert.h>
#include <sstream>

#include <physfs.h>

#include "math/rect.hpp"
#include "physfs/physfs_sdl.hpp"
#include "util/file_system.hpp"
#include "util/log.hpp"
#include "util/reader_document.hpp"
#include "util/reader_mapping.hpp"
#include "video/color.hpp"
#include "video/gl.hpp"
#include "video/sampler.hpp"
#include "video/sdl_surface.hpp"
#include "video/texture.hpp"
#include "video/video_system.hpp"

namespace {

GLenum string2wrap(const std::string& text)
{
  if (text == "clamp-to-edge")
  {
    return GL_CLAMP_TO_EDGE;
  }
  else if (text == "repeat")
  {
    return GL_REPEAT;
  }
  else if (text == "mirrored-repeat")
  {
    return GL_MIRRORED_REPEAT;
  }
  else
  {
    log_warning << "unknown texture wrap: " << text << std::endl;
    return GL_CLAMP_TO_EDGE;
  }
}

GLenum string2filter(const std::string& text)
{
  if (text == "nearest")
  {
    return GL_NEAREST;
  }
  else if (text == "linear")
  {
    return GL_LINEAR;
  }
  else
  {
    log_warning << "unknown texture filter: " << text << std::endl;
    return GL_LINEAR;
  }
}

SDLSurfacePtr duplicate_tile_borders_and_eat(SDLSurfacePtr in)
{
  // TODO looks like this logic should be in TextureManager::create_image_surface_raw instead.
  const SDL_PixelFormatDetails* details = SDL_GetPixelFormatDetails(in->format);
  if (details->bytes_per_pixel == 0)
  {
    throw std::runtime_error(
      "pixel formats < 256 colors not supported for duplicating tile borders");
  }
  int out_w = in->w + 2 * (in->w / 32);
  int out_h = in->h + 2 * (in->h / 32);
  SDLSurfacePtr out(SDL_CreateSurface(out_w, out_h, in->format));
  for (int in_y = 0, out_y = 0; out_y < out_h; ++in_y, ++out_y)
  {
    int tile_y = out_y / 34;
    int pos_y = out_y % 34;
    switch (pos_y)
    {
      case 1:
      case 33:
        // Duplicate the previous line.
        memcpy(static_cast<char*>(out->pixels) + out->pitch * out_y,
               static_cast<const char*>(out->pixels) + out->pitch * (out_y - 1),
               out->pitch);
        // Input line was not used - so do not advance.
        --in_y;
        continue;
    }

    int in_x = 0, out_x = 0;
    enum State {
      Left, // 0
      CopyLeft, // 1
      Mid, // 2..32
      CopyRight // 33
    };
    State state = Left;
    while (out_x < out_w)
    {
      int lookleft;
      int count;
      switch (state)
      {
        case Left:
          lookleft = 0;
          count = 1;
          state = CopyLeft;
          break;
        case CopyLeft:
          lookleft = 1;
          count = 1;
          state = Mid;
          break;
        case Mid:
          lookleft = 0;
          count = std::min(out_w - out_x, 31);
          state = CopyRight;
          break;
        case CopyRight:
          lookleft = 1;
          count = 1;
          state = Left;
          break;
      }
      memcpy(static_cast<char*>(out->pixels) + out->pitch * out_y +
               details->bytes_per_pixel * out_x,
             static_cast<const char*>(in->pixels) + in->pitch * in_y +
               details->bytes_per_pixel * (in_x - lookleft),
             details->bytes_per_pixel * count);
      in_x += count - lookleft;
      out_x += count;
    }
  }
  return out;
}

SDLSurfacePtr load_image(const std::string& filename)
{
  if (PHYSFS_exists(filename.c_str()))
    return SDLSurface::from_file(filename);

  // The image doesn't exist, so attempt to load a ".deprecated" version
  log_warning << "Image '" << filename << "' doesn't exist. Attempting to load \".deprecated\" version." << std::endl;
  return SDLSurface::from_file(FileSystem::strip_extension(filename) + ".deprecated" +
                               FileSystem::extension(filename));
}

SDLSurfacePtr create_image_surface(const std::string& filename, bool duplicate_tile_borders)
{
  SDLSurfacePtr surface = load_image(filename);
  if (duplicate_tile_borders)
  {
    surface = duplicate_tile_borders_and_eat(std::move(surface));
  }
  return surface;
}

} // namespace

const std::string TextureManager::s_dummy_texture = "images/engine/missing.png";

TextureManager::TextureManager() :
  m_image_textures(),
  m_surfaces(),
  m_load_successful(false)
{
}

TextureManager::~TextureManager()
{
  for (const auto& texture : m_image_textures)
  {
    if (!texture.second.expired())
    {
      log_warning << "Texture '" << std::get<0>(texture.first) << "' not freed" << std::endl;
    }
  }
  m_image_textures.clear();
  m_surfaces.clear();
}

TexturePtr
TextureManager::get(const ReaderMapping& mapping, bool duplicate_tile_borders, const std::optional<Rect>& region)
{
  std::string filename;
  if (!mapping.get("file", filename))
  {
    log_warning << "'file' tag missing" << std::endl;
  }
  else
  {
    filename = FileSystem::join(mapping.get_doc().get_directory(), filename);
  }

  std::optional<Rect> rect;
  std::vector<int> rect_v;
  if (mapping.get("rect", rect_v))
  {
    if (rect_v.size() == 4)
    {
      rect = Rect(rect_v[0], rect_v[1], rect_v[2], rect_v[3]);
    }
    else
    {
      log_warning << "'rect' requires four elements" << std::endl;
    }
  }

  GLenum wrap_s = GL_CLAMP_TO_EDGE;
  GLenum wrap_t = GL_CLAMP_TO_EDGE;

  std::vector<std::string> wrap_v;
  if (mapping.get("wrap", wrap_v))
  {
    if (wrap_v.size() == 1)
    {
      wrap_s = string2wrap(wrap_v[0]);
      wrap_t = string2wrap(wrap_v[0]);
    }
    else if (wrap_v.size() == 2)
    {
      wrap_s = string2wrap(wrap_v[0]);
      wrap_t = string2wrap(wrap_v[1]);
    }
    else
    {
      log_warning << "unknown number of wrap arguments" << std::endl;
    }
  }

  GLenum filter = GL_LINEAR;
  std::string filter_s;
  if (mapping.get("filter", filter_s))
  {
    filter = string2filter(filter_s);
  }

  Vector animate(0.0f, 0.0f);
  std::vector<float> animate_v;
  if (mapping.get("animate", animate_v))
  {
    if (animate_v.size() == 2)
    {
      animate.x = animate_v[0];
      animate.y = animate_v[1];
    }
  }

  if (region)
  {
    if (!rect)
    {
      rect = region;
    }
    else
    {
      rect->left += region->left;
      rect->top += region->top;

      rect->right = rect->left + region->get_width();
      rect->bottom = rect->top + region->get_height();
    }
  }

  return get(filename, duplicate_tile_borders, rect, Sampler(filter, wrap_s, wrap_t, animate));
}

TexturePtr
TextureManager::get(const std::string& _filename, bool duplicate_tile_borders)
{
  std::string filename = FileSystem::normalize(_filename);
  Texture::Key key(filename, duplicate_tile_borders, Rect(0, 0, 0, 0));
  auto i = m_image_textures.find(key);

  TexturePtr texture;
  if (i != m_image_textures.end())
    texture = i->second.lock();

  if (!texture) {
    texture = create_image_texture(filename, duplicate_tile_borders, Sampler());
    texture->m_cache_key = key;
    m_image_textures[key] = texture;
  }

  return texture;
}

TexturePtr
TextureManager::get(const std::string& _filename,
                    bool duplicate_tile_borders,
                    const std::optional<Rect>& rect,
                    const Sampler& sampler)
{
  std::string filename = FileSystem::normalize(_filename);
  Texture::Key key = Texture::Key(filename, duplicate_tile_borders, rect ? *rect : Rect());

  auto i = m_image_textures.find(key);

  TexturePtr texture;
  if (i != m_image_textures.end())
    texture = i->second.lock();

  if (!texture)
  {
    if (rect)
    {
      texture = create_image_texture(filename, duplicate_tile_borders, *rect, sampler);
    }
    else
    {
      texture = create_image_texture(filename, duplicate_tile_borders, sampler);
    }
    texture->m_cache_key = key;
    m_image_textures[key] = texture;
  }

  return texture;
}

void
TextureManager::reap_cache_entry(const Texture::Key& key)
{
  auto i = m_image_textures.find(key);
  if (i == m_image_textures.end())
  {
    log_warning << "no cache entry for '" << std::get<0>(key) << "'" << std::endl;
  }
  else
  {
    assert(i->second.expired());
    m_image_textures.erase(i);
  }
}

TexturePtr
TextureManager::create_image_texture(const std::string& filename, bool duplicate_tile_borders, const Rect& rect, const Sampler& sampler)
{
  m_load_successful = true;
  try
  {
    SDLSurfacePtr surface = create_image_surface_raw(filename, duplicate_tile_borders, rect, sampler);
    return VideoSystem::current()->new_texture(*surface, sampler);
  }
  catch(const std::exception& err)
  {
    log_warning << "Couldn't load texture '" << filename << "' (now using dummy texture): " << err.what() << std::endl;
    m_load_successful = false;
    return create_dummy_texture();
  }
}

const SDL_Surface&
TextureManager::get_surface(const std::string& filename, bool duplicate_tile_borders)
{
  auto i = m_surfaces.find({filename, duplicate_tile_borders});
  if (i != m_surfaces.end())
  {
    return *i->second;
  }

  SDLSurfacePtr surface = create_image_surface(filename, duplicate_tile_borders);
  const SDL_PixelFormatDetails* format = SDL_GetPixelFormatDetails(surface.get()->format);
  if (format->Rmask == 0 &&
      format->Gmask == 0 &&
      format->Bmask == 0 &&
      format->Amask == 0)
  {
    SDL_Surface* surf;
    log_debug << "Wrong surface format for image " << filename << ". Compensating." << std::endl;
    surf = SDL_ConvertSurface(const_cast<SDL_Surface*>(surface.get()), SDL_PIXELFORMAT_RGBA8888);
    surface.reset(surf);
  }
  return *(m_surfaces[{filename, duplicate_tile_borders}] = std::move(surface));
}

SDLSurfacePtr
TextureManager::create_image_surface_raw(const std::string& filename, bool duplicate_tile_borders, const Rect& rect, const Sampler& sampler)
{
  assert(rect.valid());

  const SDL_Surface& src_surface = get_surface(filename, duplicate_tile_borders);
  const SDL_PixelFormatDetails* format = SDL_GetPixelFormatDetails(src_surface.format);

  const SDL_Surface& surface = src_surface;

  SDLSurfacePtr subimage;
  if (!Rect(0, 0, surface.w, surface.h).contains(rect))
  {
    log_warning << filename << ": invalid subregion requested: image="
                << surface.w << "x" << surface.h << ", rect=" << rect << std::endl;

    subimage = SDLSurfacePtr(
      SDL_CreateSurface(rect.get_width(), rect.get_height(), src_surface.format)
    );

    Rect clipped_rect(std::max(0, rect.left),
                      std::max(0, rect.top),
                      std::min(subimage->w, rect.right),
                      std::min(subimage->w, rect.bottom));

    SDL_Rect srcrect = clipped_rect.to_sdl();
    SDL_BlitSurface(const_cast<SDL_Surface*>(&surface), &srcrect, subimage.get(), nullptr);
  }
  else
  {
    subimage = SDLSurfacePtr(SDL_CreateSurfaceFrom(
                              rect.get_width(), rect.get_height(),
                                src_surface.format,
                                static_cast<uint8_t*>(surface.pixels) +
                                  rect.top * surface.pitch +
                                  rect.left * format->bytes_per_pixel, surface.pitch));

    if (!subimage)
    {
      throw std::runtime_error("SDL_CreateSurfaceFrom() call failed");
    }
  }

  return subimage;
}

TexturePtr
TextureManager::create_image_texture(const std::string& filename, bool duplicate_tile_borders, const Sampler& sampler)
{
  m_load_successful = true;
  try
  {
    SDLSurfacePtr surface = create_image_surface(filename, duplicate_tile_borders);
    return VideoSystem::current()->new_texture(*surface, sampler);
  }
  catch (const std::exception& err)
  {
    log_warning << "Couldn't load texture '" << filename << "' (now using dummy texture): " << err.what() << std::endl;
    m_load_successful = false;
    return create_dummy_texture();
  }
}

SDLSurfacePtr
TextureManager::create_dummy_surface()
{
  // on error, try loading placeholder file
  try
  {
    SDLSurfacePtr surface = create_image_surface(s_dummy_texture, false);
    return surface;
  }
  catch (const std::exception& err)
  {
    // on error (when loading placeholder), try using empty surface,
    // when that fails to, just give up
    SDLSurfacePtr surface(SDL_CreateSurface(128, 128, SDL_GetPixelFormatForMasks(8, 0, 0, 0, 0)));
    if (!surface)
    {
      throw;
    }
    else
    {
      log_warning << "Couldn't load texture '" << s_dummy_texture << "' (now using empty one): " << err.what() << std::endl;
      return surface;
    }
  }
}

TexturePtr
TextureManager::create_dummy_texture() const
{
  SDLSurfacePtr surface = create_dummy_surface();
  return VideoSystem::current()->new_texture(*surface);
}

void
TextureManager::reload()
{
  // Reload surfaces
  for (auto& surface : m_surfaces)
  {
    SDLSurfacePtr surface_new;
    try
    {
      surface_new = create_image_surface(std::get<0>(surface.first), std::get<1>(surface.first));
    }
    catch (const std::exception& err)
    {
      log_warning << "Couldn't load texture '" << std::get<0>(surface.first) << "' (now using dummy texture): " << err.what() << std::endl;
      surface_new = create_dummy_surface();
    }
    surface.second.reset(surface_new);
  }

  // Reload textures
  for (auto& texture : m_image_textures)
  {
    auto texture_ptr = texture.second.lock();

    SDLSurfacePtr surface;
    if (std::get<2>(texture.first).empty()) // No specific rect for texture
    {
      try
      {
        surface = create_image_surface(std::get<0>(texture.first), std::get<1>(texture.first));
      }
      catch (const std::exception& err)
      {
        log_warning << "Couldn't load texture '" << std::get<0>(texture.first) << "' (now using dummy texture): " << err.what() << std::endl;
        surface = create_dummy_surface();
      }
    }
    else // Texture has a specific rect
    {
      try
      {
        surface = create_image_surface_raw(std::get<0>(texture.first), std::get<1>(texture.first), std::get<2>(texture.first), texture_ptr->get_sampler());
      }
      catch (const std::exception& err)
      {
        log_warning << "Couldn't load texture '" << std::get<0>(texture.first) << "' (now using dummy texture): " << err.what() << std::endl;
        surface = create_dummy_surface();
      }
    }

    texture_ptr->reload(*surface);
  }
}

void
TextureManager::debug_print(std::ostream& out) const
{
  size_t total_texture_pixels = 0;
  out << "textures:begin" << std::endl;
  for(const auto& it : m_image_textures)
  {
    const auto& key = it.first;

    if (it.second.lock()) {
      total_texture_pixels += std::get<2>(key).get_area();
    }

    out << "  texture "
        << " filename:" << std::get<0>(key)
        << " duplicate_tile_borders:" << std::get<1>(key)
        << " " << std::get<2>(key)
        << " " << "use_count:" << it.second.use_count() << std::endl;
  }
  out << "textures:end" << std::endl;

  size_t total_surface_pixels = 0;
  out << "surfaces:begin" << std::endl;
  for(const auto& it : m_surfaces)
  {
    const auto& filename = std::get<0>(it.first);
    bool duplicate_tile_borders = std::get<1>(it.first);
    const auto& surface = it.second;

    total_surface_pixels += surface->w * surface->h;
    out << "  surface filename:" << filename << " duplicate_tile_borders:" << duplicate_tile_borders << " " << surface->w << "x" << surface->h << std::endl;
  }
  out << "surfaces:end" << std::endl;

  out << "total texture count:" << m_image_textures.size() << std::endl;
  out << "total texture pixels:" << total_texture_pixels << std::endl;

  out << "total surface count:" << m_surfaces.size() << std::endl;
  out << "total surface pixels:" << total_surface_pixels << std::endl;
}
