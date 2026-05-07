shader dummy {
  output DummyVertexOutput {
    @semantic("SV_Position")
    float4 position;
  }

  vertex vs_main(uint vertex_id : SV_VertexID) -> DummyVertexOutput {
    DummyVertexOutput output;
    float x = vertex_id == 1u ? 3.0f : -1.0f;
    float y = vertex_id == 2u ? 3.0f : -1.0f;
    output.position = float4(x, y, 0.0f, 1.0f);
    return output;
  }

  pass default {
    vertex vs_main;
    cull none;
    depth off;
  }
}
