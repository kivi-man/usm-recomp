#pragma once
// The cars of the whole city, driven here on the city's own lanes and drawn by gpu/far_city. The game has 30 cars, only
// near the player; crowd.cpp turns one into the other so that none is seen to come or go.
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "gpu/far_city.h"

namespace far_traffic {

struct Vec { float x, y, z; };

struct Look {
    int type = 0;              // the game's: 0 a cab, 1 the car made of parts
    int nose = 0, back = 0;    // 0 to 2
    int paint = 0;             // number of its colour
};

struct Lane {
    uint32_t id = 0;           // the game's traffic_path_lane
    uint32_t road = 0, ends[2] = {};  // from the first crossing to the second, always
    uint8_t slots[2] = {};     // which of the four sides of each of them it is
    int light = 0;             // which of the city's two groups of lights stands at its end
    std::vector<Vec> p;
    std::vector<float> s;      // metres to each point
    std::vector<int> next;     // the lanes that go on from its end
    float length = 0;
    bool ns = false;           // it reaches its end along z more than x
    int side = -1;             // the lane beside it, the same way
    int from = -1, to = -1;    // its crossings, numbered
};

// how someone drives
struct Driver {
    float hurry = 0.5f;        // 0 calm to 1 in a hurry; the rest follows from it
    float headway = 1.3f;      // seconds behind the one ahead
    float room = 2.2f;         // metres to it when both stand
    float push = 1.8f, brake = 2.6f;  // m/s2 it likes to use
    float wake = 0.6f;         // seconds until it sees that it can go
};

struct Car {
    Look look;
    Driver driver;
    int lane = 0, next = 0;
    float s = 0;               // metres along the lane, beyond its length: on the way to the next one
    float over = 0;            // metres between the two
    float v = 0, want = 10;
    float a = 0;               // m/s2 until it thinks again
    float still = 0;           // seconds it has been standing, not for a red light
    float ready = 0;           // seconds it could have gone
    float calm = 0;            // seconds until it thinks of the other lane again
    float aside = 0, moved = 1;  // changing lanes: metres to its side it came from; how much of it is done
    float turn = 1;            // cosine of its turn at the crossing
    bool go = false;           // it may cross and will
    bool red = false;          // stands for a light, or behind who does
    int change = -1;           // one of the game's: the lane it should go to
    uint32_t real = 0;         // the game's car this is the driver of
    Vec at{}, ahead{0, 0, 1};  // where it is, on the road
    Vec off{};                 // from there to where the game had it, going away
    float up = 0;              // its middle over the road
};

struct Parked { Look look; Vec at, ahead; uint32_t real = 0; };  // real: the game's car on its way to be seen there

// someone who walks. look: which of the game's own people (each looks the same all the time)
struct Person {
    int look = 0;
    int lane = 0, way = 1;     // along the lane or against it
    int next = -1, enter = 1;  // over a street: to that lane, walking it that way
    float s = 0, over = 0;     // metres along the lane; of the way over the street, done: s
    float v = 1.3f, side = 0;  // metres beside the lane's middle
    float walked = 0;
    Vec at{}, ahead{0, 0, 1}, off{};
    bool around = false;         // within sight: keeps its look
};

class City;
class People {
public:
    std::vector<Lane> lanes;
    std::vector<Person> all;
    void Set(std::vector<Lane>&& l);
    int Find(uint32_t id) const;
    void Step(float seconds, const City& cars);
    void Fill(size_t want, int looks, const Vec& eye, float clear);
    // someone for one of the game's
    bool Fit(uint32_t lane, const Vec& at, const Vec& ahead, Person& p);

private:
    void Place(Person& p);
    void Leave(Person& p, const City& cars);
    float Random() { seed_ = seed_ * 1664525 + 1013904223; return float(seed_ >> 8) / 16777216.0f; }
    struct Way { int lane; bool end; uint32_t node; bool street, ns; };  // an end of a lane; over a street to it
    std::vector<std::vector<Way>> ways_;           // from each lane's start and end (lane * 2 + end)
    std::vector<std::pair<uint32_t, int>> ids_;
    std::vector<float> until_;
    uint32_t seed_ = 77003;
};

class City {
public:
    // the game's lights, one clock for the whole city (traffic_signal_mgr): the group that has its turn; 2 green, 1 yellow
    void Lights(int group, int state);
    bool Walk(uint32_t node, bool ns) const;      // they have just turned for those who walk along z, or x
    static Driver Someone(float hurry);
    void Choose(Car& c);                          // where it goes next
    void Head(Car& c, int next);                  // c goes to that lane next, -1 not known
    std::vector<Lane> lanes;
    std::vector<Car> cars;
    std::vector<Parked> parked;
    void Set(std::vector<Lane>&& l);              // finds what follows what, puts cars everywhere
    int Find(uint32_t id) const;                  // a lane by the game's address
    // the nearest place on a lane: metres along it; how far from it
    float Along(int lane, const Vec& p, float* away = nullptr) const;
    Vec Point(int lane, float s, Vec* ahead) const;
    // a car for one of the game's: on one of its lanes or on the way from it (then: to that lane). False: on none
    bool Fit(const std::vector<uint32_t>& on, uint32_t then, const Vec& at, const Vec& ahead, Car& c);
    int Segment(int lane, float s) const;
    // theirs: the drivers of the game's cars, where those are; they get a, change. walkers: who is on a street near eye
    void Step(float seconds, const std::vector<Car*>& theirs, const std::vector<Vec>& walkers, const Vec& eye);
    long changes = 0;
    void Fill(size_t want, const Vec& eye, float clear);  // more cars, none nearer than clear
    // what to draw of them; none within hide metres of eye
    const gpu::far_city::Mover* Draw(const Vec& eye, float hide, uint32_t* count);

    static gpu::far_city::Mover Drawn(const Look& k, const Vec& at, const Vec& ahead);

private:
    void Place(Car& c);
    bool Red(const Lane& l) const { return l.light == group_ ? state_ != 2 && state_ != 1 : state_ != 0; }
    bool Yellow(const Lane& l) const { return l.light == group_ && state_ == 1; }
    float Think(Car& c, size_t i, float seconds, bool close);
    void Beside(Car& c, size_t i);
    bool Free(const Car& c, float left, bool close);
    float Random() { seed_ = seed_ * 1664525 + 1013904223; return float(seed_ >> 8) / 16777216.0f; }
    std::vector<std::pair<uint32_t, int>> ids_;
    std::vector<float> until_;                    // metres of lanes up to each, to pick one by length
    struct On { float s, v; Car* car; bool here; };  // a car on a lane; here: not only on its way to it
    std::vector<std::vector<On>> on_;
    struct Path { Car* car; int from, next; Vec a, b; };  // who crosses, straight from a to b
    std::vector<std::vector<Path>> inside_;       // each crossing's
    std::vector<std::vector<int>> into_;          // the lanes that end there
    std::unordered_map<uint32_t, int> node_;      // their numbers, by the game's address
    std::vector<int> used_;                       // of inside_, in this step
    std::vector<float> age_, away_;               // each lane: seconds since its drivers thought, metres from the player
    std::vector<Vec> walkers_;
    int group_ = 0, state_ = 2;
    double turned_ = 0;                           // when they last did
    uint32_t steps_ = 0;
    double time_ = 0;
    uint32_t seed_ = 20051;
};

}  // namespace far_traffic
