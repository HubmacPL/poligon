// The fragment shader of a full-screen or mesh render pass: the pass's Pass for every pixel.
// Private to the engine.
#if PASS_KIND == PASS_KIND_MESH
PassOutput main(PassVaryings input) {
    return Pass(input);
}
#else
PassOutput main(PassInput input) {
    return Pass(input);
}
#endif
