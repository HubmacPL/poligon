// Seven storage buffers and no samplers: only the heap of views fills up. Slot 0 has the color,
// the others white.
#define SLOT(n)                         \
    [[vk::binding(n, 2)]]               \
    ByteAddressBuffer buffer##n : register(t##n, space2);

SLOT(0) SLOT(1) SLOT(2) SLOT(3) SLOT(4) SLOT(5) SLOT(6)

#define READ(n) asfloat(buffer##n.Load4(0))

float4 main() : SV_Target {
    return READ(0) * READ(1) * READ(2) * READ(3) * READ(4) * READ(5) * READ(6);
}
