/* The Kilrathi Saga's ix sound library, which the PlayStation build
 * leaves out: sound.c and gr.c call it only while bIxAudioEnabled is set,
 * and it never is. */
#include "wc1.h"

#ifdef PS1_WC2
unsigned int g_dwStreamerMode;
#else
unsigned int dwIxStreamerStatus;
#endif

int IxSample::ix_sample_load_wav(void *, int)
{
    return 0;
}

#ifdef PS1_WC2
int IxSample::ix_sample_load_raw(void *, int, int, int, int)
{
    return 0;
}
#endif

void IxSound::ix_system_sound_set_volume(unsigned short)
{
}

void IxSound::ix_sound_set_delete_on_stop(int)
{
}

extern "C" {

int ix_system_init(void)
{
    return 0;
}

void ix_system_service_sounds(void)
{
}

void ix_system_shutdown(void)
{
}

void ix_system_configure(int, void *)
{
}

void ix_system_set_master_volume(unsigned short)
{
}

void ix_system_set_voice_count(int)
{
}

IxSample *ix_system_new_sample(void)
{
    return 0;
}

void ix_system_delete_all_samples(void)
{
}

IxSound *ix_system_new_sound(IxSample *)
{
    return 0;
}

void ix_system_delete_sound(IxSound *)
{
}

void ix_system_delete_all_sounds(void)
{
}

void __fastcall ix_sound_start(IxSound *)
{
}

int __fastcall ix_sound_is_playing(IxSound *)
{
    return 0;
}

#ifdef PS1_WC2
void __fastcall ix_sound_stop(IxSound *)
{
}

void __fastcall ix_sound_release(IxSound *)
{
}

int ix_sound_is_live(const IxSound *)
{
    return 0;
}

unsigned short ix_streamer_get_volume(void)
{
    return 0;
}
#endif

int ix_streamer_init(void)
{
    return 0;
}

void ix_streamer_destroy(void)
{
}

void ix_streamer_configure(int, void *)
{
}

int ix_streamer_open_stream_file(char *)
{
    return 0;
}

void ix_streamer_close_stream_file(void)
{
}

void ix_streamer_audio_play(void)
{
}

void ix_streamer_audio_stop(void)
{
}

void ix_streamer_set_intensity(unsigned char)
{
}

void ix_streamer_set_trigger(char)
{
}

void ix_streamer_force_trigger(char)
{
}

void ix_streamer_set_volume(unsigned short)
{
}

}
