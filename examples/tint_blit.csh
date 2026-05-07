shader tint_blit {
  resource texture2d<float4> scene : texture(0, 0);
  resource sampler linear_clamp : sampler(0, 0);

  uniform Params : constants(0, 0) {
    @mutable @colour @label("Tint")
    float4 tint = float4(1.0, 1.0, 1.0, 1.0);

    @mutable @range(0.0, 4.0) @default(1.0)
    float exposure = 1.0;
  }

  input FragmentIn {
    @location(0)
    float2 uv;
  }

  fragment main(FragmentIn input) -> @target(0) float4 {
    float4 texel = sample(scene, linear_clamp, input.uv);
    return texel * tint * exposure;
  }

  pass default {
    fragment main;
    blend alpha;
    cull none;
    depth off;
  }
}
