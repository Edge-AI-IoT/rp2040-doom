//
// Copyright(C) 1993-1996 Id Software, Inc.
// Copyright(C) 2005-2014 Simon Howard
// Copyright(C) 2008 David Flater
// Copyright(C) 2021-2022 Graham Sanderson
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//	System interface for sound.
//

#include "config.h"

#include <string.h>
#include <assert.h>
#include <doom/sounds.h>
#include <z_zone.h>

#include "deh_str.h"
#include "i_sound.h"
#include "m_misc.h"
#include "w_wad.h"

#include "doomtype.h"
#include "i_picosound.h"
#include "pico/audio_i2s.h"
#include "pico/binary_info.h"
#include "hardware/gpio.h"
#if PICODOOM_LCD && PICODOOM_SOUND == 1
#include "i_pcspeaker.h"
#endif
#if PICODOOM_LCD && PICODOOM_SOUND == 2
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/pwm.h"
#endif

#define ADPCM_BLOCK_SIZE 128
#define ADPCM_SAMPLES_PER_BLOCK_SIZE 249
#define LOW_PASS_FILTER
#define MIX_MAX_VOLUME 128
typedef struct channel_s channel_t;

static volatile enum {
    FS_NONE,
    FS_FADE_OUT,
    FS_FADE_IN,
    FS_SILENT,
} fade_state;
#define FADE_STEP 8 // must be power of 2
uint16_t fade_level;

struct channel_s
{
    const uint8_t *data;
    const uint8_t *data_end;
    uint32_t offset;
    uint32_t step;
    uint8_t left, right; // 0-255
    uint8_t decompressed_size;
#if SOUND_LOW_PASS
    uint8_t alpha256;
#endif
    int8_t decompressed[ADPCM_SAMPLES_PER_BLOCK_SIZE];
};

static struct audio_buffer_pool *producer_pool;

#if PICODOOM_LCD && PICODOOM_SOUND == 2
// ======================= PWM audio output (EP-0172 buzzer) ==================
//
// The mixer below produces interleaved stereo S16. This output downmixes it to
// mono, turns each sample into a 10-bit PWM duty value and writes those into a
// ring buffer. One DMA channel streams the ring into the PWM slice's compare
// register, paced by DMA timer 0 at the sample rate, and the read address wraps
// inside the ring so the stream never stops. The PWM carrier is clk_sys / 1024,
// about 264kHz, so the buzzer only ever sees the audio band.
//
// A piezo buzzer is loudest around 2-4kHz and has almost no bass, so expect
// thin, buzzy sound rather than hi-fi.

#define PWM_AUDIO_PIN 13
#define PWM_AUDIO_BITS 10
#define PWM_AUDIO_WRAP ((1u << PWM_AUDIO_BITS) - 1u)
#define PWM_AUDIO_SILENCE (1u << (PWM_AUDIO_BITS - 1u))
// one chunk is one mixer buffer; the ring holds several, giving about 80ms of
// slack if the game loop is late
#define PWM_AUDIO_CHUNK 1024
#define PWM_AUDIO_RING_BITS 12
#define PWM_AUDIO_RING (1u << PWM_AUDIO_RING_BITS)

static uint32_t __aligned(4) pwm_audio_ring[PWM_AUDIO_RING];
static uint32_t pwm_audio_write;      // next ring word the mixer will fill
static int pwm_audio_dma_chan = -1;
static uint pwm_audio_slice;
static bool pwm_audio_started;

static inline uint32_t pwm_audio_duty(int32_t sample) {
    // -32768..32767 -> 0..1023, in the high half of the compare register (the
    // buzzer is on channel B of the slice)
    int32_t v = (sample >> 6) + (int32_t) PWM_AUDIO_SILENCE;
    if (v < 0) v = 0;
    if (v > (int32_t) PWM_AUDIO_WRAP) v = (int32_t) PWM_AUDIO_WRAP;
    return (uint32_t) v << 16;
}

// how much room the ring has ahead of the DMA's read position
static uint32_t pwm_audio_free_words(void) {
    if (!pwm_audio_started) return 0;
    uint32_t play = (uint32_t) (dma_channel_hw_addr(pwm_audio_dma_chan)->read_addr -
                                (uint32_t) pwm_audio_ring) >> 2;
    return (play + PWM_AUDIO_RING - pwm_audio_write) & (PWM_AUDIO_RING - 1);
}

static void pwm_audio_write_buffer(const audio_buffer_t *buffer) {
    const int16_t *samples = (const int16_t *) buffer->buffer->bytes;
    uint32_t count = buffer->sample_count;
    if (count > buffer->max_sample_count) count = buffer->max_sample_count;
    for (uint32_t i = 0; i < count; i++) {
        // the mixer writes left then right
        int32_t mono = ((int32_t) samples[2 * i] + (int32_t) samples[2 * i + 1]) / 2;
        pwm_audio_ring[pwm_audio_write] = pwm_audio_duty(mono);
        pwm_audio_write = (pwm_audio_write + 1) & (PWM_AUDIO_RING - 1);
    }
    // the transfer counter is 32 bit and would run out after about a day
    if (dma_channel_hw_addr(pwm_audio_dma_chan)->transfer_count < 0x40000000u) {
        dma_channel_set_trans_count(pwm_audio_dma_chan, 0xffffffffu, false);
    }
}

static void pwm_audio_init(void) {
    for (uint i = 0; i < PWM_AUDIO_RING; i++) pwm_audio_ring[i] = pwm_audio_duty(0);

    gpio_set_function(PWM_AUDIO_PIN, GPIO_FUNC_PWM);
    pwm_audio_slice = pwm_gpio_to_slice_num(PWM_AUDIO_PIN);
    uint chan = pwm_gpio_to_channel(PWM_AUDIO_PIN);

    pwm_config cfg = pwm_get_default_config();
    pwm_config_set_clkdiv(&cfg, 1.0f);
    pwm_config_set_wrap(&cfg, PWM_AUDIO_WRAP);
    pwm_init(pwm_audio_slice, &cfg, false);
    pwm_set_chan_level(pwm_audio_slice, chan, PWM_AUDIO_SILENCE);

    pwm_audio_dma_chan = dma_claim_unused_channel(false);
    if (pwm_audio_dma_chan < 0) return;

    // pace one transfer per sample period
    uint32_t pace = (uint32_t) (((uint64_t) clock_get_hz(clk_sys) * 256u) / PICO_SOUND_SAMPLE_FREQ);
    dma_hw->timer[0] = ((pace >> 8) << 16) | ((pace & 0xffu) << 8);

    dma_channel_config c = dma_channel_get_default_config(pwm_audio_dma_chan);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
    channel_config_set_read_increment(&c, true);
    channel_config_set_write_increment(&c, false);
    channel_config_set_dreq(&c, DREQ_DMA_TIMER0);
    channel_config_set_ring(&c, false, PWM_AUDIO_RING_BITS + 2); // wrap the read address
    dma_channel_configure(pwm_audio_dma_chan, &c,
                          &pwm_hw->slice[pwm_audio_slice].cc, pwm_audio_ring,
                          0xffffffffu, false);

    pwm_audio_write = 0;
    pwm_audio_started = true;
    dma_channel_start(pwm_audio_dma_chan);
    pwm_set_enabled(pwm_audio_slice, true);
}

// No pico_audio pool or connection is needed here: the ring above absorbs the
// audio, so one static mixer buffer is enough. Only one core may mix into it at
// a time; if the other core is already mixing we skip this call, which is
// harmless because the ring holds about 80ms of slack.
static uint8_t __aligned(4) pwm_audio_bytes[PWM_AUDIO_CHUNK * 4];
static mem_buffer_t pwm_audio_mem;
static audio_buffer_t pwm_audio_buffer;
static volatile bool pwm_audio_mixing;

static void pwm_audio_buffer_init(void) {
    pwm_audio_mem.size = sizeof(pwm_audio_bytes);
    pwm_audio_mem.bytes = pwm_audio_bytes;
    pwm_audio_mem.flags = 0;
    pwm_audio_buffer.buffer = &pwm_audio_mem;
    pwm_audio_buffer.format = NULL; // set by I_Pico_InitSound, once producer_format exists
    pwm_audio_buffer.sample_count = 0;
    pwm_audio_buffer.max_sample_count = PWM_AUDIO_CHUNK;
    pwm_audio_buffer.user_data = 0;
    pwm_audio_buffer.next = NULL;
}

static audio_buffer_t *pwm_audio_take_buffer(void) {
    if (__atomic_test_and_set(&pwm_audio_mixing, __ATOMIC_ACQ_REL)) return NULL;
    pwm_audio_buffer.sample_count = 0;
    return &pwm_audio_buffer;
}

static void pwm_audio_give_buffer(audio_buffer_t *buffer) {
    (void) buffer;
    __atomic_clear(&pwm_audio_mixing, __ATOMIC_RELEASE);
}
#else
#define pwm_audio_take_buffer() take_audio_buffer(producer_pool, false)
#define pwm_audio_give_buffer(b) give_audio_buffer(producer_pool, (b))
#endif // PICODOOM_LCD && PICODOOM_SOUND == 2

static struct audio_format audio_format = {
        .format = AUDIO_BUFFER_FORMAT_PCM_S16,
        .sample_freq = PICO_SOUND_SAMPLE_FREQ,
        .channel_count = 2,
};

static struct audio_buffer_format producer_format = {
        .format = &audio_format,
        .sample_stride = 4
};

// ====== FROM ADPCM-LIB =====
#define CLIP(data, min, max) \
if ((data) > (max)) data = max; \
else if ((data) < (min)) data = min;

/* step table */
static const uint16_t step_table[89] = {
        7, 8, 9, 10, 11, 12, 13, 14,
        16, 17, 19, 21, 23, 25, 28, 31,
        34, 37, 41, 45, 50, 55, 60, 66,
        73, 80, 88, 97, 107, 118, 130, 143,
        157, 173, 190, 209, 230, 253, 279, 307,
        337, 371, 408, 449, 494, 544, 598, 658,
        724, 796, 876, 963, 1060, 1166, 1282, 1411,
        1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
        3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
        7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
        15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
        32767
};

/* step index tables */
static const int index_table[] = {
        /* adpcm data size is 4 */
        -1, -1, -1, -1, 2, 4, 6, 8
};
// =============================

static void (*music_generator)(audio_buffer_t *buffer);

static boolean sound_initialized = false;
static channel_t channels[NUM_SOUND_CHANNELS];

static boolean use_sfx_prefix;

static inline bool is_channel_playing(int channel) {
    return channels[channel].decompressed_size != 0;
}

static inline void stop_channel(int channel) {
    channels[channel].decompressed_size = 0;
}

static bool check_and_init_channel(int channel) {
    return sound_initialized && ((uint)channel) < NUM_SOUND_CHANNELS;
}

int adpcm_decode_block_s8(int8_t *outbuf, const uint8_t *inbuf, int inbufsize)
{
#if 1
    int samples = 1, chunks;

    if (inbufsize < 4)
        return 0;

    int32_t pcmdata = (int16_t) (inbuf [0] | (inbuf [1] << 8));
    *outbuf++ = pcmdata>>8u;
    int index = inbuf[2];

    if (index < 0 || index > 88 || inbuf [3])     // sanitize the input a little...
        return 0;

    inbufsize -= 4;
    inbuf += 4;

    chunks = inbufsize / 4;
    samples += chunks * 8;

    while (chunks--) {
        for (int i = 0; i < 4; ++i) {
            int step = step_table[index], delta = step >> 3;

            if (*inbuf & 1) delta += (step >> 2);
            if (*inbuf & 2) delta += (step >> 1);
            if (*inbuf & 4) delta += step;
            if (*inbuf & 8) delta = -delta;

            pcmdata += delta;
            index += index_table [*inbuf & 0x7];
            CLIP(index, 0, 88);
            CLIP(pcmdata, -32768, 32767);
            outbuf [i * 2] = pcmdata>>8u;

            step = step_table[index], delta = step >> 3;

            if (*inbuf & 0x10) delta += (step >> 2);
            if (*inbuf & 0x20) delta += (step >> 1);
            if (*inbuf & 0x40) delta += step;
            if (*inbuf & 0x80) delta = -delta;

            pcmdata += delta;
            index += index_table[(*inbuf >> 4) & 0x7];
            CLIP(index, 0, 88);
            CLIP(pcmdata, -32768, 32767);
            outbuf [i * 2 + 1] = pcmdata>>8u;
            inbuf++;
        }

        outbuf += 8;
    }

    return samples;
#else
    extern int adpcm_decode_block (int16_t *outbuf, const uint8_t *inbuf, size_t inbufsize, int channels);
    static int16_t tmp[ADPCM_SAMPLES_PER_BLOCK_SIZE];
    int samples = adpcm_decode_block(tmp, inbuf, inbufsize, 1);
    for(int s=0;s<samples;s++) {
        outbuf[s] = tmp[s] / 256;
    }
    return samples;
#endif
}

static void decompress_buffer(channel_t *channel) {
    if (channel->data == channel->data_end) {
        channel->decompressed_size = 0;
    } else {
        int block_size = MIN(ADPCM_BLOCK_SIZE, channel->data_end - channel->data);
        channel->decompressed_size = adpcm_decode_block_s8(channel->decompressed, channel->data, block_size);
        assert(channel->decompressed_size && channel->decompressed_size <= sizeof(channel->decompressed));
        channel->data += block_size;
    }
}

static boolean init_channel_for_sfx(channel_t *ch, const sfxinfo_t *sfxinfo, int pitch)
{
    int lumpnum = sfx_mut(sfxinfo)->lumpnum;
    int lumplen = W_LumpLength(lumpnum);

    const uint8_t *data = W_CacheLumpNum(lumpnum, PU_STATIC); // we don't track because we assume in ROWAD anyway

    if (lumplen < 8 || data[0] != 0x03 || data[1] != 0x80) // note 0x80 i.e. only support compressed right now
    {
        return false;
    }

    // 16 bit sample rate field, 32 bit length field

//    int length = (data[7] << 24) | (data[6] << 16) | (data[5] << 8) | data[4];
//    length -= 40; // 8 for header, 32 because we didn't updated it in lump converter (which cuts of unused 16 bit leading/leadout)
//    if (length <= 0) {
//        return false;
//    }
    int length = lumplen - 8;
//    printf("channel %d lump %d size %d at %p len2 %d\n", (int)(ch-channels), lumpnum, lumplen, data, length);

    ch->data = data + 8;
    ch->data_end = ch->data + length;

    uint32_t sample_freq = (data[3] << 8) | data[2];
    if (pitch == NORM_PITCH)
        ch->step = sample_freq * 65536 / PICO_SOUND_SAMPLE_FREQ;
    else
        ch->step = (uint32_t)((sample_freq * pitch) * 65536ull / (PICO_SOUND_SAMPLE_FREQ * pitch));

    decompress_buffer(ch); // we need non-zero decompressed size if playing
    ch->offset = 0;

#if SOUND_LOW_PASS
//    const float dt = 1.0f / PICO_SOUND_SAMPLE_FREQ;
//    const float rc = 1.0f / (3.14f * sample_freq);
//    const float alpha = dt / (rc + dt);
//    ch->alpha256 = (int)(256*alpha);
    ch->alpha256 = 256u * 201u * sample_freq / (201u * sample_freq + 64u * (uint)PICO_SOUND_SAMPLE_FREQ);
#endif
    return true;
}

static void GetSfxLumpName(const sfxinfo_t *sfx, char *buf, size_t buf_len)
{
    // Linked sfx lumps? Get the lump number for the sound linked to.
    if (sfx->link != NULL)
    {
        sfx = sfx->link;
    }

    // Doom adds a DS* prefix to sound lumps; Heretic and Hexen don't
    // do this.

    if (use_sfx_prefix)
    {
        M_snprintf(buf, buf_len, "ds%s", DEH_String(sfx->name));
    }
    else
    {
        M_StringCopy(buf, DEH_String(sfx->name), buf_len);
    }
}

static void I_Pico_PrecacheSounds(should_be_const sfxinfo_t *sounds, int num_sounds)
{
    // no-op
}

static int I_Pico_GetSfxLumpNum(should_be_const sfxinfo_t *sfx)
{
    char namebuf[9];
    GetSfxLumpName(sfx, namebuf, sizeof(namebuf));
    return W_GetNumForName(namebuf);
}

static void I_Pico_UpdateSoundParams(int handle, int vol, int sep)
{
    int left, right;

    if (!sound_initialized || handle < 0 || handle >= NUM_SOUND_CHANNELS)
    {
        return;
    }

#if PICODOOM_LCD && PICODOOM_SOUND == 1
    (void) sep;
    pcspeaker_set_volume(vol);
    return;
#endif

    // todo graham seems unnecessary
    left = ((254 - sep) * vol) / 127;
    right = ((sep) * vol) / 127;

    if (left < 0) left = 0;
    else if ( left > 255) left = 255;
    if (right < 0) right = 0;
    else if (right > 255) right = 255;

    channels[handle].left = left;
    channels[handle].right = right;
}

static int I_Pico_StartSound(should_be_const sfxinfo_t *sfxinfo, int channel, int vol, int sep, int pitch)
{
#if PICODOOM_LCD && PICODOOM_SOUND == 1
    // the buzzer plays one effect at a time; a new one replaces it
    pcspeaker_start(sfxinfo->name, vol);
    return channel;
#else
    if (!check_and_init_channel(channel)) return -1;

    stop_channel(channel);
    channel_t *ch = &channels[channel];
    if (!init_channel_for_sfx(ch, sfxinfo, pitch)) {
        assert(!is_channel_playing(channel)); // don't expect to have to mark it sotpped
    }
    I_Pico_UpdateSoundParams(channel, vol, sep);
    return channel;
#endif
}

static void I_Pico_StopSound(int channel)
{
#if PICODOOM_LCD && PICODOOM_SOUND == 1
    (void) channel;
    pcspeaker_stop();
#else
    if (check_and_init_channel(channel)) {

    }
#endif
}

static boolean I_Pico_SoundIsPlaying(int channel)
{
#if PICODOOM_LCD && PICODOOM_SOUND == 1
    (void) channel;
    return pcspeaker_playing();
#else
    if (!check_and_init_channel(channel)) return false;
    return is_channel_playing(channel);
#endif
}

static void I_Pico_UpdateSound(void)
{
    if (!sound_initialized) return;
#if PICODOOM_LCD && PICODOOM_SOUND == 1
    // PC speaker mode: the buzzer plays its own tone list from a timer, so
    // there is nothing to mix and no audio buffers to fill
    return;
#elif PICODOOM_LCD && PICODOOM_SOUND == 2
    // only mix when the PWM ring has room for a whole buffer, otherwise we
    // would run the OPL emulator far more often than the audio needs
    if (pwm_audio_free_words() < PWM_AUDIO_CHUNK) return;
#endif

    // todo note this is called from D_Main around the game loop, which is fast enough now but may not be.
    //  we can either poll more frequently, or use IRQ but then we have to be careful with threading (both OPL and channels)
    // todo hopefully at least we can run the AI fast enough.
    audio_buffer_t *buffer = pwm_audio_take_buffer();
    if (buffer) {
        if (music_generator) {
            // todo think about volume; this already has a (<< 3) in it
            music_generator(buffer);
        } else {
            memset(buffer->buffer->bytes, 0, buffer->buffer->size);
        }
        for(int ch=0; ch < NUM_SOUND_CHANNELS; ch++) {
            if (is_channel_playing(ch)) {
                channel_t *channel = &channels[ch];
                assert(channel->decompressed_size);
                int voll = channel->left/2;
                int volr = channel->right/2;
                uint offset_end = channel->decompressed_size * 65536;
                assert(channel->offset < offset_end);
                int16_t *samples = (int16_t *)buffer->buffer->bytes;
#if SOUND_LOW_PASS
                int alpha256 = channel->alpha256;
                int beta256 = 256 - alpha256;
                int sample = channel->decompressed[channel->offset >> 16];
#endif
                for(int s=0;s<buffer->max_sample_count;s++) {
#if !SOUND_LOW_PASS
                    int sample = channel->decompressed[channel->offset >> 16];
#else
                    // todo graham, note that since we are all at the same frequency (and it isn't the end
                    //  of the world anyway, we could do this across all channels at once)
                    sample = (beta256 * sample + alpha256 * channel->decompressed[channel->offset >> 16]) / 256;
#endif
                    *samples++ += sample * voll;
                    *samples++ += sample * volr;
                    channel->offset += channel->step;
                    if (channel->offset >= offset_end) {
                        channel->offset -= offset_end;
                        decompress_buffer(channel);
                        offset_end = channel->decompressed_size * 65536;
                        if (channel->offset >= offset_end) {
                            stop_channel(ch);
                            break;
                        }
                    }
                }
            }
        }
        buffer->sample_count = buffer->max_sample_count;
        if (fade_state == FS_SILENT) {
            memset(buffer->buffer->bytes, 0, buffer->buffer->size);
        } else if (fade_state != FS_NONE) {
            int16_t *samples = (int16_t *)buffer->buffer->bytes;
            int fade_step = fade_state == FS_FADE_IN ? FADE_STEP : -FADE_STEP;
            int i;
            for(i=0;i<buffer->sample_count * 2 && fade_level;i+=2) {
                samples[i] = (samples[i] * (int)fade_level) >> 16;
                samples[i+1] = (samples[i+1] * (int)fade_level) >> 16;
                fade_level += fade_step;
            }
            if (!fade_level) {
                if (fade_state == FS_FADE_OUT) {
                    for(;i<buffer->sample_count * 2;i++) {
                        samples[i] = 0;
                    }
                    fade_state = FS_SILENT;
                } else {
                    fade_state = FS_NONE;
                }
            }
        }
#if PICODOOM_LCD && PICODOOM_SOUND == 2
        pwm_audio_write_buffer(buffer);
#endif
        pwm_audio_give_buffer(buffer);
    }
}

static void I_Pico_ShutdownSound(void)
{
    if (!sound_initialized)
    {
        return;
    }
#if PICODOOM_LCD && PICODOOM_SOUND == 1
    pcspeaker_stop();
#endif
    sound_initialized = false;
}

static boolean I_Pico_InitSound(boolean _use_sfx_prefix)
{
    int i;
    use_sfx_prefix = _use_sfx_prefix;

    // todo this will likely need adjustment - maybe with IRQs/double buffer & pull from audio we can make it quite small
#if PICODOOM_LCD && PICODOOM_SOUND == 1
    pcspeaker_init();
#elif PICODOOM_LCD && PICODOOM_SOUND == 2
    pwm_audio_buffer_init();
    pwm_audio_buffer.format = &producer_format;
    pwm_audio_init();
    if (!pwm_audio_started) {
        panic("PicoAudio: unable to start PWM audio.\n");
    }
#else
    producer_pool = audio_new_producer_pool(&producer_format, 2, 1024); // todo correct size

    struct audio_i2s_config config = {
            .data_pin = PICO_AUDIO_I2S_DATA_PIN,
            .clock_pin_base = PICO_AUDIO_I2S_CLOCK_PIN_BASE,
            .dma_channel = 6,
            .pio_sm = 0,
    };

    const struct audio_format *output_format;
    output_format = audio_i2s_setup(&audio_format, &config);
    if (!output_format) {
        panic("PicoAudio: Unable to open audio device.\n");
    }

#if INCREASE_I2S_DRIVE_STRENGTH
    bi_decl(bi_program_feature("12mA I2S"));
    gpio_set_drive_strength(PICO_AUDIO_I2S_DATA_PIN, GPIO_DRIVE_STRENGTH_12MA);
    gpio_set_drive_strength(PICO_AUDIO_I2S_CLOCK_PIN_BASE, GPIO_DRIVE_STRENGTH_12MA);
    gpio_set_drive_strength(PICO_AUDIO_I2S_CLOCK_PIN_BASE+1, GPIO_DRIVE_STRENGTH_12MA);
#endif
    // we want to pass thr
    bool ok = audio_i2s_connect_extra(producer_pool, false, 0, 0, NULL);
    assert(ok);
    audio_i2s_set_enabled(true);
#endif

    sound_initialized = true;
    return true;
}

static snddevice_t sound_pico_devices[] =
{
    SNDDEVICE_SB,
};

sound_module_t sound_pico_module =
{
    sound_pico_devices,
    arrlen(sound_pico_devices),
    I_Pico_InitSound,
    I_Pico_ShutdownSound,
    I_Pico_GetSfxLumpNum,
    I_Pico_UpdateSound,
    I_Pico_UpdateSoundParams,
    I_Pico_StartSound,
    I_Pico_StopSound,
    I_Pico_SoundIsPlaying,
    I_Pico_PrecacheSounds,
};

bool I_PicoSoundIsInitialized(void) {
    return sound_initialized;
}

void I_PicoSoundSetMusicGenerator(void (*generator)(audio_buffer_t *buffer)) {
    music_generator = generator;
}

#if PICO_ON_DEVICE
void I_PicoSoundFade(bool in) {
    fade_state = in ? FS_FADE_IN : FS_FADE_OUT;
    fade_level = in ? FADE_STEP : 0x10000 - FADE_STEP;
}

bool I_PicoSoundFading(void) {
    return fade_state == FS_FADE_IN || fade_state == FS_FADE_OUT;
}
#endif
