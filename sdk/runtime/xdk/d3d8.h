#pragma once
#include <mutex>

#include "gpu/far_city.h"
#include "gpu/night_fire.h"
#include "gpu/rooms.h"
#include "gpu/sea.h"
#include "gpu/state.h"

namespace d3d {

gpu::State& State();
std::recursive_mutex& Lock();
// the far city into the targets as they are now (gpu/far_city.h)
void FarCity(const gpu::far_city::View& v);
// our own sea (gpu/sea.h) into them
void Sea(const gpu::sea::View& v);
// a story moment's fire (gpu/night_fire.h), after all else of the world
void Fire(const gpu::night_fire::View& v);
// before the shadows are laid over the picture: none within these boxes (gpu/rooms.h)
void Rooms(const gpu::rooms::View& v);

}  // namespace d3d
