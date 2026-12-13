#include "sound.h"

#include <math.h>

enum { CHUNK = 512, FADE = SOUND_RATE / 50 };

static const float HARD_LANDING = 12; /* m/s: full volume from here */
static const float QUIETER_BY_HALF = 12; /* metres */
static const float SOFT_LANDING = 3;  /* below this, silent */

/* ---- Making the sounds ---- */

/* A tone that slides from one pitch to another and dies away. Times in seconds. */
struct Tone { float start, from, to, slide, decay, volume; };

/* A hiss that dies away. Lower tone = duller. */
struct Noise { float start, decay, tone, volume; };

static void add_tone(float *const out, const struct Tone t)
{
    float turn = 0;
    for (int i = (int)(t.start * SOUND_RATE); i < SOUND_RATE; i++) {
        const float time = (float)i / SOUND_RATE - t.start;
        const float pitch = t.to + (t.from - t.to) * expf(-time / t.slide);
        const float attack = fminf(time / 0.001f, 1); /* no click at the start */
        turn = fmodf(turn + pitch / SOUND_RATE, 1);
        out[i] += sinf(turn * 2 * acosf(-1)) * expf(-time / t.decay) * attack * t.volume;
    }
}

static void add_noise(float *const out, const struct Noise n)
{
    unsigned random = 12345;
    float smooth = 0;
    for (int i = (int)(n.start * SOUND_RATE); i < SOUND_RATE; i++) {
        const float time = (float)i / SOUND_RATE - n.start;
        random = random * 1664525u + 1013904223u;
        const float hiss = (float)(random >> 16) / 32768 - 1;
        smooth += (hiss - smooth) * n.tone;
        out[i] += smooth * expf(-time / n.decay) * n.volume;
    }
}

/* One or more plain notes, each starting a little after the one before. */
static void add_notes(float *const out, const float *const pitches, const int count,
                      const float gap, const float decay, const float volume)
{
    for (int i = 0; i < count; i++)
        add_tone(out, (struct Tone){ (float)i * gap, pitches[i], pitches[i], 1, decay, volume });
}

static void make_sounds(struct Sound *const s)
{
    float *const pistol = s->samples[EVENT_PISTOL];
    add_noise(pistol, (struct Noise){ 0, 0.02f, 0.7f, 0.7f });
    add_noise(pistol, (struct Noise){ 0, 0.07f, 0.15f, 0.6f });
    add_tone(pistol, (struct Tone){ 0, 220, 70, 0.03f, 0.07f, 0.6f });

    float *const sniper = s->samples[EVENT_SNIPER];
    add_noise(sniper, (struct Noise){ 0, 0.025f, 0.9f, 0.8f });            /* crack */
    add_noise(sniper, (struct Noise){ 0, 0.18f, 0.12f, 0.7f });            /* rumble */
    add_tone(sniper, (struct Tone){ 0, 160, 45, 0.05f, 0.14f, 0.8f });     /* thump */
    add_tone(sniper, (struct Tone){ 0, 2400, 320, 0.09f, 0.16f, 0.22f });  /* zap */

    /* Short, as it plays 32 times a second. */
    add_tone(s->samples[EVENT_LIGHTNING], (struct Tone){ 0, 340, 110, 0.02f, 0.03f, 0.22f });
    add_noise(s->samples[EVENT_LIGHTNING], (struct Noise){ 0, 0.02f, 0.8f, 0.15f });

    add_noise(s->samples[EVENT_ROCKETS], (struct Noise){ 0, 0.25f, 0.08f, 1.1f });
    add_tone(s->samples[EVENT_ROCKETS], (struct Tone){ 0, 90, 240, 0.2f, 0.18f, 0.4f });

    add_noise(s->samples[EVENT_EMPTY], (struct Noise){ 0, 0.005f, 0.9f, 0.4f });
    add_noise(s->samples[EVENT_RELOAD], (struct Noise){ 0, 0.01f, 0.5f, 0.4f });
    add_noise(s->samples[EVENT_RELOAD], (struct Noise){ 0.15f, 0.015f, 0.3f, 0.5f });
    add_noise(s->samples[EVENT_READY], (struct Noise){ 0, 0.006f, 0.6f, 0.4f });
    add_tone(s->samples[EVENT_READY], (struct Tone){ 0.03f, 620, 620, 1, 0.025f, 0.25f });
    add_noise(s->samples[EVENT_SWITCH], (struct Noise){ 0, 0.03f, 0.25f, 0.4f });

    add_notes(s->samples[EVENT_HIT], (const float[]){ 980 }, 1, 0, 0.06f, 0.35f);
    float *const head = s->samples[EVENT_HEADSHOT];
    add_notes(head, (const float[]){ 1570, 2350 }, 2, 0.05f, 0.14f, 0.35f);
    add_tone(head, (struct Tone){ 0, 4230, 4230, 1, 0.05f, 0.15f });       /* metallic */
    add_tone(s->samples[EVENT_KILL], (struct Tone){ 0.12f, 520, 520, 1, 0.1f, 0.3f });
    add_tone(s->samples[EVENT_KILL], (struct Tone){ 0.21f, 780, 780, 1, 0.16f, 0.3f });
    add_tone(s->samples[EVENT_SHIELD_BROKE], (struct Tone){ 0, 2600, 500, 0.06f, 0.1f, 0.3f });
    add_noise(s->samples[EVENT_SHIELD_BROKE], (struct Noise){ 0, 0.08f, 0.9f, 0.25f });

    add_noise(s->samples[EVENT_MELEE], (struct Noise){ 0, 0.06f, 0.2f, 0.6f });
    add_noise(s->samples[EVENT_MELEE_HIT], (struct Noise){ 0, 0.05f, 0.3f, 0.8f });
    add_tone(s->samples[EVENT_MELEE_HIT], (struct Tone){ 0, 140, 60, 0.03f, 0.1f, 0.8f });
    add_noise(s->samples[EVENT_THROW], (struct Noise){ 0, 0.07f, 0.12f, 0.6f });
    add_notes(s->samples[EVENT_BOUNCE], (const float[]){ 1900, 1300 }, 2, 0.004f, 0.02f, 0.25f);
    add_noise(s->samples[EVENT_BLAST], (struct Noise){ 0, 0.3f, 0.06f, 2.2f });
    add_noise(s->samples[EVENT_BLAST], (struct Noise){ 0, 0.05f, 0.6f, 0.8f });
    add_tone(s->samples[EVENT_BLAST], (struct Tone){ 0, 110, 32, 0.08f, 0.25f, 1.0f });

    add_notes(s->samples[EVENT_PICKUP], (const float[]){ 440, 660 }, 2, 0.06f, 0.06f, 0.3f);
    add_notes(s->samples[EVENT_POWERUP], (const float[]){ 330, 440, 660, 880 }, 4, 0.08f, 0.15f, 0.3f);
    add_tone(s->samples[EVENT_TELEPORT], (struct Tone){ 0, 150, 1300, 0.12f, 0.16f, 0.35f });
    add_tone(s->samples[EVENT_TELEPORT], (struct Tone){ 0.08f, 1300, 400, 0.12f, 0.16f, 0.2f });
    add_notes(s->samples[EVENT_WON], (const float[]){ 520, 660, 780, 1040 }, 4, 0.12f, 0.2f, 0.35f);
    add_notes(s->samples[EVENT_LOST], (const float[]){ 440, 370, 310, 220 }, 4, 0.14f, 0.2f, 0.35f);
    add_tone(s->samples[EVENT_HURT], (struct Tone){ 0, 200, 90, 0.04f, 0.07f, 0.6f });
    add_tone(s->samples[EVENT_MY_SHIELD_BROKE], (struct Tone){ 0, 900, 120, 0.12f, 0.2f, 0.6f });
    add_tone(s->samples[EVENT_RECHARGE], (struct Tone){ 0, 200, 900, 0.5f, 0.45f, 0.25f });
    add_tone(s->samples[EVENT_DIED], (struct Tone){ 0, 400, 50, 0.25f, 0.35f, 0.7f });

    add_tone(s->samples[SOUND_JUMP], (struct Tone){ 0, 130, 240, 0.06f, 0.05f, 0.3f });
    add_noise(s->samples[SOUND_JUMP], (struct Noise){ 0, 0.03f, 0.15f, 0.3f });

    add_tone(s->samples[SOUND_DOUBLE_JUMP], (struct Tone){ 0, 180, 520, 0.08f, 0.1f, 0.35f });
    add_noise(s->samples[SOUND_DOUBLE_JUMP], (struct Noise){ 0, 0.05f, 0.25f, 0.3f });

    add_tone(s->samples[SOUND_LAND], (struct Tone){ 0, 120, 55, 0.03f, 0.06f, 0.6f });
    add_noise(s->samples[SOUND_LAND], (struct Noise){ 0, 0.035f, 0.1f, 0.6f });

    for (int id = 0; id < SOUND_COUNT; id++) /* no click at the end */
        for (int i = 0; i < FADE; i++)
            s->samples[id][SOUND_RATE - 1 - i] *= (float)i / FADE;
}

/* ---- Playing them ---- */

static void mix(struct Sound *const s, float *const out, const int count)
{
    for (int i = 0; i < count; i++) out[i] = 0;
    for (int n = 0; n < MAX_VOICES; n++) {
        struct Voice *const v = &s->voices[n];
        for (int i = 0; i < count && v->at < SOUND_RATE; i++)
            out[i] += s->samples[v->id][v->at++] * v->volume;
    }
    /* Many sounds at once get squeezed instead of crackling. */
    for (int i = 0; i < count; i++) out[i] = tanhf(out[i]) * s->volume;
}

/* SDL calls this from its own thread, with the stream locked. */
static void SDLCALL feed(void *const data, SDL_AudioStream *const stream, int needed,
                         const int total)
{
    (void)total;
    float chunk[CHUNK];
    for (; needed > 0; needed -= (int)sizeof chunk) {
        mix(data, chunk, CHUNK);
        SDL_PutAudioStreamData(stream, chunk, sizeof chunk);
    }
}

void sound_open(struct Sound *const s, const float volume)
{
    s->stream = NULL;
    s->volume = volume;
    for (int i = 0; i < MAX_VOICES; i++) s->voices[i].at = SOUND_RATE;
    make_sounds(s);

    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "256"); /* ask for a short delay */
    const SDL_AudioSpec spec = { SDL_AUDIO_F32, 1, SOUND_RATE };
    if (SDL_InitSubSystem(SDL_INIT_AUDIO))
        s->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, feed, s);
    if (!s->stream || !SDL_ResumeAudioStreamDevice(s->stream))
        SDL_Log("no sound: %s", SDL_GetError());
}

void sound_close(struct Sound *const s)
{
    SDL_DestroyAudioStream(s->stream);
    s->stream = NULL;
}

void sound_play(struct Sound *const s, const int id, const float volume)
{
    if (!s->stream) return;
    SDL_LockAudioStream(s->stream);
    int oldest = 0; /* or finished */
    for (int i = 1; i < MAX_VOICES; i++)
        if (s->voices[i].at > s->voices[oldest].at) oldest = i;
    s->voices[oldest] = (struct Voice){ id, 0, volume };
    SDL_UnlockAudioStream(s->stream);
}

void sound_tick(struct Sound *const s, const struct Fight *const f)
{
    const struct Player *const before = &f->fighters[ME].before, *const now = &f->fighters[ME].player;
    for (int i = 0; i < f->event_count; i++)
        sound_play(s, (int)f->events[i].kind, 1 / (1 + f->events[i].distance / QUIETER_BY_HALF));

    if (before->ground == ON_GROUND && now->ground == IN_AIR && now->climb > 0)
        sound_play(s, now->double_jump > 0 ? SOUND_JUMP : SOUND_DOUBLE_JUMP, 0.6f);
    if (before->ground == IN_AIR && now->ground == ON_GROUND && -before->climb > SOFT_LANDING)
        sound_play(s, SOUND_LAND, fminf(-before->climb / HARD_LANDING, 1));
}
