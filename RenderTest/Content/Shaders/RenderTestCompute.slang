RWStructuredBuffer<uint> u_Output;

[shader("compute")]
[numthreads(64, 1, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    u_Output[dispatchThreadId.x] = dispatchThreadId.x + 1;
}
