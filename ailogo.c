/* ailogo.c — значки ChatGPT и Claude (4.7): нарисованы заново, tools/ailogo.py. Знаки принадлежат OpenAI и Anthropic,
   здесь они только показывают, какой сайт откроется */
#include "runix.h"
#include "ailogo.inc"
void ai_logo(int claude)
{
    gfx_mask(m_tile, 96, 4, 0, 24, 24, claude ? 0xDB7A58 : 0xFFFFFF, claude ? 0xD96742 : 0xF0F0F2);
    gfx_mask(claude ? m_claude : m_gpt, 96, 4, 0, 24, 24, claude ? 0xFFFAF7 : 0x0D0D0D, claude ? 0xFFF3EE : 0x0D0D0D);
}
