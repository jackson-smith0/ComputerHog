#include "platform/sim/sdl_input.hpp"

#include <SDL.h>

#include <deque>

namespace hog {
namespace {

std::deque<KeyEdge> g_edges;
bool g_quit = false;

int watch(void*, SDL_Event* ev) {
  if (ev->type == SDL_QUIT) g_quit = true;
  if (ev->type != SDL_KEYDOWN && ev->type != SDL_KEYUP) return 0;
  if (ev->key.repeat != 0) return 0;
  const bool down = ev->type == SDL_KEYDOWN;
  switch (ev->key.keysym.sym) {
    case SDLK_1: case SDLK_KP_1: g_edges.push_back({Key::kPower, down}); break;
    case SDLK_2: case SDLK_KP_2: g_edges.push_back({Key::kLap, down}); break;
    case SDLK_3: case SDLK_KP_3: g_edges.push_back({Key::kStart, down}); break;
    case SDLK_ESCAPE: g_quit = true; break;
    default: break;
  }
  return 0;
}

}  // namespace

void sdl_input_install() { SDL_AddEventWatch(watch, nullptr); }

std::optional<KeyEdge> sdl_input_next() {
  if (g_edges.empty()) return std::nullopt;
  KeyEdge e = g_edges.front();
  g_edges.pop_front();
  return e;
}

bool sdl_input_quit_requested() { return g_quit; }

}  // namespace hog
