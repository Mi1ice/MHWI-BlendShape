#pragma once

// Generated from NFA-003, NFA-006 and EXP-004.
namespace mouth {
struct Bone { unsigned index, function, parent, parentSlot; };
inline constexpr Bone bones[]{
    {63, 373, 2, 0},
    {66, 390, 63, 1},
    {67, 389, 63, 1},
    {68, 388, 63, 1},
    {69, 387, 63, 1},
    {70, 386, 63, 1},
    {73, 393, 63, 1},
    {76, 399, 63, 1},
    {85, 376, 63, 1},
    {88, 383, 63, 1},
    {89, 382, 63, 1},
    {90, 381, 63, 1},
    {91, 380, 63, 1},
    {92, 379, 63, 1},
    {93, 372, 63, 1},
    {94, 404, 2, 0},
    {100, 407, 2, 0},
    {103, 408, 2, 0},
    {104, 406, 2, 0},
    {105, 403, 2, 0},
    {106, 405, 2, 0},
};
inline constexpr unsigned jawSlot = 15;
inline constexpr double head[3][4]{{1.0, 0.0, 0.0, 1.9999999494757503e-05}, {0.0, 1.0, 0.0, 12.800000190734863}, {0.0, 0.0, 1.0, 3.5}};
struct Point { unsigned landmark, boneSlot; double weight, xyz[3]; };
inline constexpr Point points[]{
    {0, 1, 1.0, {-2.0999999488680032e-05, -0.3425728976726532, 2.217438280582428}},
    {1, 15, 1.0, {-0.07000951812169587, -1.0502335390680777, 8.970450181657647}},
    {2, 12, 0.4496578540678482, {-0.00035000001116713975, -0.06110885739326477, 0.009487509727478027}},
    {2, 11, 0.1652003961414069, {-0.9223300505564112, -0.23428276181221008, 0.21272599697113037}},
    {2, 13, 0.1652003961414069, {0.9216299962117773, -0.23428276181221008, 0.21272599697113037}},
    {2, 1, 0.08993157677403407, {-0.00035000001116713975, -0.5026009380817413, 2.915726065635681}},
    {2, 9, 0.06940371491459224, {-0.007622000122864847, -0.827753335237503, -0.656589150428772}},
    {2, 10, 0.030303030980355805, {-1.779330043880691, 0.08039924502372742, 0.7297261953353882}},
    {2, 14, 0.030303030980355805, {1.778629989536057, 0.08039924502372742, 0.7297261953353882}},
    {3, 4, 0.385141734612827, {-0.000310000002173183, -0.027995944023132324, -0.008842706680297852}},
    {3, 3, 0.17204301251519113, {0.9412479762622752, -0.05868422985076904, 0.22106719017028809}},
    {3, 5, 0.17204301251519113, {-0.9418680305889211, -0.05868422985076904, 0.22106719017028809}},
    {3, 1, 0.13098728803158502, {-0.000310000002173183, -0.6714810132980347, 2.755112409591675}},
    {3, 7, 0.08993157844914025, {-0.000310000002173183, 0.6925193071365356, -0.08857274055480957}},
    {3, 2, 0.025415445030653235, {1.7638459567615428, -0.0069321393966674805, 0.794386625289917}},
    {3, 6, 0.024437928845412234, {-1.7644660110881887, -0.0069321393966674805, 0.794386625289917}},
};
inline constexpr double closedTooth = -0.20745329920684696, closedPitch = -1.7102936984832482;
inline constexpr double lipMin = 4.0, lipMax = 15.75617;
inline constexpr double toothMin = 2, toothMax = 17.08529;
inline constexpr double pitchMin = 1.5, pitchMax = 8.34696;
inline constexpr unsigned char appearance[]{255, 255, 255, 255, 1, 0, 0, 0, 0, 17, 17, 17, 255, 254, 83, 87, 165, 0, 0, 48, 43, 1, 0, 0, 0, 5, 5, 5, 5, 5};
inline constexpr char restHash[] = "b58aaac9b1a22e308b0ca601ad8c5806cceef2fe30f2a27e9ed1c66c89310df8";
inline constexpr char functionMap[] = "ffff000102ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7d7b7a7c7e7f79787776737475800f10191b1a15141312111817161d1e292728232221201f2425262b2c2d3b2e3c3937333530313a3834362f323d3e1c2a0a08030c0d0907050b0e5d3f53545556575c5b5a5958404146454443424b4a494847514f4d4c4e5052695e6a6864670462605f61066b636c72ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff6566ffffffffffffffff6d6e6f7071ffff818283ffff";
}
