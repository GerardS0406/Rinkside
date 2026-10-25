#version 450
#if defined(PIXEL) || defined(SAMPLE)
#extension GL_ARB_fragment_shader_interlock : require
#ifdef SAMPLE
layout(sample_interlock_ordered) in;
#else
layout(pixel_interlock_ordered) in;
#endif
#endif
layout(set = 0, binding = 0, std430) coherent buffer Counts { uint count[]; };
void main() {
#if defined(PIXEL) || defined(SAMPLE)
  beginInvocationInterlockARB();
#endif
  uint i = uint(gl_FragCoord.y) * 256u + uint(gl_FragCoord.x);
  // Deliberately non-atomic. The unlocked variant is a negative control.
  uint previous = count[i];
  count[i] = previous + 1u;
#if defined(PIXEL) || defined(SAMPLE)
  memoryBarrierBuffer();
  endInvocationInterlockARB();
#endif
}
