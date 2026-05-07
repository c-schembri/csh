shader draw_2d {
  resource texture2d_array<float4> textures : texture_array(0, 1);
  resource sampler_array texture_samplers : sampler_array(1, 1);
  resource sampler point_clamp_sampler : sampler(0, 2);
  resource sampler linear_clamp_sampler : sampler(1, 2);
  resource sampler point_repeat_sampler : sampler(2, 2);
  resource sampler linear_repeat_sampler : sampler(3, 2);

  uniform DrawFrame : constants(0, 0) {
    float2 screen_size;
    float2 camera_target;
    float2 camera_offset;
    float camera_zoom;
    float camera_rotation;
  }

  input DrawVertexInput {
    @semantic("POSITION", 0)
    float2 quad_pos;
    @semantic("POSITION", 1)
    float4 position_size;
    @semantic("POSITION", 2)
    float4 origin_rotation;
    @semantic("TEXCOORD", 0)
    float4 uv_rect;
    @semantic("COLOR", 0)
    uint4 colours;
    @semantic("TEXCOORD", 1)
    uint texture_index;
    @semantic("TEXCOORD", 2)
    uint flags;
    @semantic("TEXCOORD", 3)
    float z;
  }

  output DrawVertexOutput {
    @semantic("SV_Position")
    float4 position;
    @semantic("TEXCOORD", 0)
    float2 uv;
    @nointerpolation @semantic("TEXCOORD", 1)
    uint texture_index;
    @nointerpolation @semantic("TEXCOORD", 2)
    uint flags;
    @semantic("COLOR", 0)
    float4 colour;
  }

  function float4 unpack_rgba(uint colour) {
    return float4(
      float(colour & 0xffu),
      float((colour >> 8) & 0xffu),
      float((colour >> 16) & 0xffu),
      float((colour >> 24) & 0xffu)) / 255.0f;
  }

  vertex vs_main(DrawVertexInput input, uint vertex_id : SV_VertexID) -> DrawVertexOutput {
    DrawVertexOutput output;
    bool is_triangle = (input.flags & 8u) != 0u;
    float2 position;
    if (is_triangle)
    {
      uint triangle_vertex_id = vertex_id % 3u;
      if (triangle_vertex_id == 0u)
      {
        position = input.position_size.xy;
      }
      else if (triangle_vertex_id == 1u)
      {
        position = input.position_size.zw;
      }
      else
      {
        position = input.origin_rotation.xy;
      }
    }
    else
    {
      float2 local = input.quad_pos * input.position_size.zw - input.origin_rotation.xy;
      float s = sin(input.origin_rotation.z);
      float c = cos(input.origin_rotation.z);
      float2 rotated = float2(local.x * c - local.y * s, local.x * s + local.y * c);
      position = input.position_size.xy + rotated;
    }

    bool screen_space = (input.flags & 1u) != 0u;
    float2 camera_pos = position - drawFrame.camera_target;
    if (!screen_space)
    {
      float camera_s = sin(-drawFrame.camera_rotation);
      float camera_c = cos(-drawFrame.camera_rotation);
      camera_pos = float2(camera_pos.x * camera_c - camera_pos.y * camera_s, camera_pos.x * camera_s + camera_pos.y * camera_c);
    }

    float2 screen_pos = screen_space ? position : camera_pos * drawFrame.camera_zoom + drawFrame.camera_offset;
    if ((input.flags & 2u) != 0u)
    {
      screen_pos = floor(screen_pos + float2(0.5f, 0.5f));
    }

    float2 ndc;
    ndc.x = (screen_pos.x / drawFrame.screen_size.x) * 2.0f - 1.0f;
#if CSHADER_D3D12
    ndc.y = 1.0f - (screen_pos.y / drawFrame.screen_size.y) * 2.0f;
#else
    ndc.y = (screen_pos.y / drawFrame.screen_size.y) * 2.0f - 1.0f;
#endif
    output.position = float4(ndc, input.z, 1.0f);

    output.uv = is_triangle ? float2(0.0f, 0.0f) : input.uv_rect.xy + input.quad_pos * input.uv_rect.zw;
    if (vertex_id == 0u)
    {
      output.colour = unpack_rgba(input.colours.x);
    }
    else if (vertex_id == 1u)
    {
      output.colour = unpack_rgba(input.colours.y);
    }
    else if (vertex_id == 2u)
    {
      output.colour = unpack_rgba(input.colours.z);
    }
    else
    {
      output.colour = unpack_rgba(input.colours.w);
    }
    output.texture_index = input.texture_index;
    output.flags = input.flags;
    return output;
  }

  fragment ps_main(DrawVertexOutput input) -> @target(0) float4 {
    if ((input.flags & 4u) != 0u)
    {
      float2 circle_pos = input.uv * 2.0f - 1.0f;
      if (dot(circle_pos, circle_pos) > 1.0f)
      {
        discard;
      }
    }

    uint texture_index = NonUniformResourceIndex(input.texture_index);
#if CSHADER_D3D12
    bool point_filter = (input.flags & 16u) != 0u;
    bool repeat_wrap = (input.flags & 32u) != 0u;
    float4 texel;
    if (point_filter && repeat_wrap)
    {
      texel = textures[texture_index].Sample(point_repeat_sampler, input.uv);
    }
    else if (point_filter)
    {
      texel = textures[texture_index].Sample(point_clamp_sampler, input.uv);
    }
    else if (repeat_wrap)
    {
      texel = textures[texture_index].Sample(linear_repeat_sampler, input.uv);
    }
    else
    {
      texel = textures[texture_index].Sample(linear_clamp_sampler, input.uv);
    }
#else
    float4 texel = textures[texture_index].Sample(texture_samplers[texture_index], input.uv);
#endif
    return texel * input.colour;
  }

  pass default {
    vertex vs_main;
    fragment ps_main;
    blend alpha;
    cull none;
    depth off;
  }
}
