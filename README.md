# cshader

`cshader` is a small shader language and single-header C11 compiler that emits Vulkan-oriented HLSL, D3D12-oriented HLSL, Metal source, and JSON-compatible reflection metadata.

The library is distributed as one stb-style header:

```c
#define CSHADER_IMPLEMENTATION
#include "cshader.h"
```

## Embedding

```c
#define CSHADER_IMPLEMENTATION
#include "cshader.h"

int main(void) {
  const char *source =
    "shader tint_blit {"
    "  resource texture2d<float4> scene : texture(0, 0);"
    "  resource sampler linear_clamp : sampler(0, 0);"
    "  uniform Params : constants(0, 0) {"
    "    @mutable @colour @label(\"Tint\")"
    "    float4 tint = float4(1.0, 1.0, 1.0, 1.0);"
    "  }"
    "  input FragmentIn { @location(0) float2 uv; }"
    "  fragment main(FragmentIn input) -> @target(0) float4 {"
    "    return sample(scene, linear_clamp, input.uv) * tint;"
    "  }"
    "  pass default { fragment main; blend alpha; cull none; depth off; }"
    "}";

  cshader_result result = cshader_compile_cstr(source, CSHADER_TARGET_VULKAN_HLSL);
  if (!result.ok) {
    /* result.error_message is owned by result. */
    cshader_result_free(&result);
    return 1;
  }

  /* result.source and result.reflection_json are owned by result. */
  cshader_result_free(&result);
  return 0;
}
```

Override allocation before including the implementation:

```c
#define CSHADER_MALLOC(size) my_malloc(size)
#define CSHADER_REALLOC(ptr, size) my_realloc(ptr, size)
#define CSHADER_FREE(ptr) my_free(ptr)
#define CSHADER_IMPLEMENTATION
#include "cshader.h"
```

Define `CSHADER_NO_STDIO` to omit `cshader_compile_file` and `cshader_write_file`.

## Language Shape

```c
shader shader_name {
  resource texture2d<float4> scene : texture(0, 0);
  resource sampler linear_clamp : sampler(0, 0);

  uniform Params : constants(0, 0) {
    @mutable @colour @label("Tint")
    float4 tint = float4(1.0, 1.0, 1.0, 1.0);

    @mutable @range(0.0, 4.0)
    float exposure = 1.0;
  }

  input FragmentIn {
    @location(0) float2 uv;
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
```

Top-level declarations are `resource`, `uniform`, `input`, `output`, `function`, `vertex`, `fragment`, `compute`, reserved future stages, and `pass`.

## Resources

```c
resource texture2d<float4> scene : texture(0, 0);
resource texture2d_array<float4> textures : texture_array(0, 1);
resource sampler linear_clamp : sampler(0, 0);
resource sampler_array texture_samplers : sampler_array(1, 1);
```

Bindings are `(index, space)`. Space defaults to `0` when omitted.

## Uniform Reflection

Uniform fields can be annotated for editor/runtime tooling:

```c
uniform Params : constants(0, 0) {
  @mutable @range(0.0, 1.0) @label("Alpha")
  float alpha = 1.0;

  @mutable @colour @category("Palette")
  float4 tint = float4(1.0, 1.0, 1.0, 1.0);
}
```

Supported field attributes are `@mutable`, `@colour`, `@range(min, max)`, `@default(value)`, `@label("Text")`, `@category("Text")`, `@unit("Text")`, and `@advanced`.

Reflection is emitted as JSON-compatible text containing field names, types, offsets, sizes, mutability, UI kind, ranges, defaults, labels, categories, and units.

## Inputs, Outputs, And Stages

```c
input VertexIn {
  @semantic("POSITION", 0) float2 position;
  @semantic("TEXCOORD", 0) float2 uv;
}

output VertexOut {
  @semantic("SV_Position") float4 position;
  @location(0) float2 uv;
}

vertex vs_main(VertexIn input) -> VertexOut { ... }
fragment ps_main(VertexOut input) -> @target(0) float4 { ... }
compute cs_main(uint3 id : SV_DispatchThreadID) -> void { ... }
```

Supported v1 stages are vertex, fragment, and compute. Reserved future stages parse but fail emission with an explicit error: geometry, hull, domain, mesh, task, ray_generation/raygen, ray_miss/miss, and ray_closest_hit/closest_hit.

## Portable Intrinsics

The emitter rewrites these portable helpers where needed: `sample`, `sample_level`, `discard`, `mix`, `fract`, `lerp`, `saturate`, `clamp`, `min`, `max`, `dot`, `normalize`, `sin`, `cos`, `floor`, `smoothstep`, `ddx`, and `ddy`.

`mix` becomes `lerp` for HLSL. `fract` becomes `frac` for HLSL. Bare uniform field references become generated constant-buffer references.

## Examples

See `examples/` for:

- `dummy.csh`
- `draw_2d.csh`
- `tint_blit.csh`
- `oil_ignite_strip.csh`
