#include <Shaders/Streaming/TextureFeedback.h>

[[vk::push_constant]] ClearTextureFeedbackConstants GConstants;

FE_NUM_THREADS(256, 1, 1)
void main(uint word : SV_DispatchThreadID)
{
    if (word < GConstants.m_wordCount)
        GConstants.m_output.Get()[word] = 0;
}
