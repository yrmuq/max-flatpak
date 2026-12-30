#include <assert.h>

void _ZN12QMediaPlayer14setAudioOutputEP12QAudioOutput(void *player, void *output)
{
    assert(player == output);
    ++*(int *)player;
}
