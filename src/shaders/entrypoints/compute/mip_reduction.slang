// Reduction Operations
#define REDUCE_OP_MAX 0
#define REDUCE_OP_MIN 1
#define REDUCE_OP_AVG 2

[[vk::constant_id(0)]] const uint kWorkgroupSize = 16;

struct PushData
{
  int isFirstPass;
  int reductionOp;
};

[[vk::push_constant]]
ConstantBuffer<PushData> pushConst;

[[vk::binding(0, 0)]] Texture2D<float> inDepthMip;
[[vk::binding(1, 0)]] RWTexture2D<float> outDepthMip;

/**********************************************************/
float reduce(float a, float b, int op)
/**********************************************************/
{
    switch(op)
    {
        case REDUCE_OP_MIN:
            return min(a, b);
        case REDUCE_OP_AVG:
            return a + b;
        case REDUCE_OP_MAX:
        default:
            return max(a, b);
    }
}

/**********************************************************/
[shader("compute")]
[numthreads(kWorkgroupSize, kWorkgroupSize, 1)]
void computeMain(uint3 threadId : SV_DispatchThreadID) 
/**********************************************************/
{
    uint2 outDim;
    outDepthMip.GetDimensions(outDim.x, outDim.y);

    if (threadId.x >= outDim.x || threadId.y >= outDim.y) return;

    if (pushConst.isFirstPass == 1) 
    {
        float depth = inDepthMip.Load(int3(threadId.xy, 0)).r;
        outDepthMip[threadId.xy] = depth;
    } 
    else 
    {
        uint2 inDim;
        inDepthMip.GetDimensions(inDim.x, inDim.y);

        // An odd size leaves one row or column over, which the last texel
        // covers as well
        uint2 first = threadId.xy * 2;
        uint2 last = min(first + 1, inDim - 1);
        if (threadId.x == outDim.x - 1) last.x = inDim.x - 1;
        if (threadId.y == outDim.y - 1) last.y = inDim.y - 1;

        float result = inDepthMip.Load(int3(first, 0)).r;
        for (uint y = first.y; y <= last.y; ++y)
        {
            for (uint x = first.x; x <= last.x; ++x)
            {
                if (x == first.x && y == first.y) continue;
                result = reduce(result, inDepthMip.Load(int3(x, y, 0)).r,
                                pushConst.reductionOp);
            }
        }
        if (pushConst.reductionOp == REDUCE_OP_AVG)
        {
            uint2 count = last - first + 1;
            result /= float(count.x * count.y);
        }
        outDepthMip[threadId.xy] = result;
    }
}

