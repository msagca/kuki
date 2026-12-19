#ifndef KUKI_WALKER_HLSLI
#define KUKI_WALKER_HLSLI
// `Walker`: someone in a crowd, for the kernel that moves them and for those that look out for them.
struct Walker {
  float2 position;
  float2 heading;
  float speed;
  float pace;
  float scale;
  uint tint;
  uint street;
  uint at;
  uint destination;
  float side;
};
#endif
