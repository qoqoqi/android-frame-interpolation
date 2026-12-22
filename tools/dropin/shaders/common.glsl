// Shared by all passes. The bindings above this line come from ../slots.py: U, S0, S1, I0.., O0..
// Positions are counted in texels of the feature images: one texel is 4x4 pixels of its pyramid level.
// A pass that has little to say writes it into the first texels of its image and leaves the rest alone.
// The last texel (corner) of an image carries numbers about the whole frame.
#define LUMA vec3(0.299, 0.587, 0.114)
const int LAST = 6, FIRST = 3;            // of the seven steps, coarse to fine, 3 to 6 search
#ifndef PITCH
#define PITCH 6.0                         // block pitch of the finest step
#endif
#ifndef STRIDE
#define STRIDE 3.0                        // between the samples of a comparison
#endif
float pitchOf(int step) { return step == LAST ? PITCH : 4.0; }
ivec2 gridOf(ivec2 size, float pitch) { return ivec2(ceil(vec2(size) / pitch)); }
ivec2 cellsOf(ivec2 size) { return (size + 2) / 3; }   // HUD masks: 3x3 texels each

// two 16 bit numbers in an RGBA8 texel
vec4 pack16(uvec2 u) { return vec4(u.x >> 8, u.x & 255u, u.y >> 8, u.y & 255u) / 255.0; }
uvec2 unpack16(vec4 c) { uvec4 b = uvec4(c * 255.0 + 0.5); return uvec2(b.x << 8 | b.y, b.z << 8 | b.w); }
vec4 packVector(vec2 v) { return pack16(uvec2(clamp(ivec2(round(v * 256.0)) + 32768, 0, 65535))); }
vec2 unpackVector(vec4 c) { return vec2(ivec2(unpack16(c)) - 32768) / 256.0; }
vec4 packCost(vec2 c) { return pack16(uvec2(clamp(c * 0.5, 0.0, 1.0) * 65535.0 + 0.5)); }
vec2 unpackCost(vec4 c) { return vec2(unpack16(c)) * (2.0 / 65535.0); }

bool same(ivec2 a, ivec2 b) { return a.x == b.x && a.y == b.y; }
bool zero(vec2 a) { return a.x == 0.0 && a.y == 0.0; }

// Slot 280 runs in the search (gamma) and in the HUD part (delta) with the same inputs. Their images are not the same,
// so a later pass of each part leaves a mark there for the next frame. Without a mark the slot does both jobs.
// One program declares every storage image that is read as r32f, so only match.comp reads one, only its first channel, and
// never stores in that one (O1). What it reads there saves time or adds a candidate; a wrong value does no harm.
const float MARK_SEARCH = 0.2, MARK_HUD = 0.8;

// What the images of the two parts hold, with grid = gridOf(size, PITCH) and cells = cellsOf(size):
//   O0 of match     vectors, beside them costs (+grid.x); below (+grid.y) the search's misses and beside those the vectors tried
//   O1 of match     search: last pair's vectors twice, the second moved along (+grid.y). HUD: confidence, four texels in one, beside it
//                   (+half.x) changes seen lately, below (+half.y) the vectors tried. A vector takes four texels: see spread()
ivec2 halfOf(ivec2 size) { return (size + 1) / 2; }
vec4 spread(vec4 v, int k) { return vec4(v[k], 0.0, 0.0, 0.0); }
