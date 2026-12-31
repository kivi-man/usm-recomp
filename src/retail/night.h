#pragma once
// The night of his death, for story_moments.cpp: the people in the street, the fire behind him and what they look at.
#include <cstdint>

struct X86Context;

// where they would stand: a loose half circle before `hero`, the way `ahead` (level); false: there is no room for enough of them
bool NightPlan(X86Context& ctx, uint8_t* base, const float hero[3], const float ahead[3], int least);
void NightShow(bool night, bool people);  // the fire; and the people
void NightStep(uint8_t* base, const float hero[3], float seconds, float turned);  // turned: 0 to him, 1 past him
float NightNear(const float hero[3], const float way[3]);  // metres to the nearest of them that way
bool NightStage();   // far_city.cpp: something of ours will come or is there
void NightDraw(X86Context& ctx, uint8_t* base);  // crowd.cpp, with the hero: the people
void NightFire(uint8_t* base, uint32_t scene);   // ocean.cpp, after a scene's see-through things
bool NightHides(const float at[3]);              // crowd.cpp: what stands in the street of its own
void NightOver();
