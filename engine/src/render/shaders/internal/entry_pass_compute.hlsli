// The compute shader of a compute render pass: the pass's PassCompute per thread. Private to
// the engine.
[numthreads(PASS_THREADS_X, PASS_THREADS_Y, PASS_THREADS_Z)]
void main(uint3 id : SV_DispatchThreadID) {
    PassCompute(id);
}
