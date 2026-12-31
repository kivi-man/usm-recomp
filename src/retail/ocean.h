#pragma once
// Our sea, for whoever tells a story with it (gpu/sea.h draws it). Only the picture: what the game does when somebody falls in
// stays at its own height.

constexpr float kSeaLevel = -3;  // the game's

// the still water at that height in metres (streets are at 0), its waves `strength` times as high (1 the usual, 0 flat); over_land: also where
// the game has no sea, so that it can stand in the streets. Holds until SeaCalm. Call it every frame to let it rise
void SeaSet(float level, float strength, bool over_land);
void SeaCalm();   // as always
void SeaExpect(bool flood);  // one will come: ours is made ready, also where the setting says the console's
bool SeaFlood();             // it can come now
bool SeaLine(float x, float y, float way[3]);  // the way from the camera through a point of the last picture, 0 to 1 from the left and the top
bool SeaOurs();   // ours is drawn: the setting is on and its file is there (never on Android)
