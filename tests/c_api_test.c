/* Drives an engine through the C functions only, linked against the shared library. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ngen/engine_sim.h"

#define RATE 48000
#define BLOCK (RATE / 120)

static int failed = 0;

static void check(int fine, const char *what) {
    printf("%s  %s\n", fine ? "ok   " : "WRONG", what);
    failed += !fine;
}

/* Returns the highest sound, or -1 when a sample was no number. */
static float drive(esim_handle_t *sim, const esim_controls_t *controls, float seconds) {
    float sound[BLOCK], loudest = 0;
    int i, k;
    esim_set_controls(sim, controls);
    for (i = 0; i < (int)(seconds * 120); i++) {
        esim_step_physics(sim, 1.0f / 120);
        esim_render_audio(sim, sound, BLOCK);
        for (k = 0; k < BLOCK; k++) {
            if (!isfinite(sound[k]))
                return -1;
            if (fabsf(sound[k]) > loudest)
                loudest = fabsf(sound[k]);
        }
    }
    return loudest;
}

/* The list of engines, both sounds, tuning and the dyno. */
static void extras(esim_handle_t *sim) {
    static char json[65536];
    esim_controls_t c;
    esim_telemetry_t before, after;
    esim_engine_info_t info;
    float rpm[64], nm[64], loud, other, most = 0;
    uint32_t i, points, length;
    int all = 1;
    char *number;
    time_t start;
    for (i = 0; i < esim_preset_count(); i++)
        all = all && strlen(esim_preset_name(i)) && strlen(esim_preset_title(i)) && esim_load_preset(sim, esim_preset_name(i));
    check(all && i == 20 && !esim_preset_name(i) && !esim_preset_title(i), "all listed engines load");
    memset(&c, 0, sizeof c);
    c.condition = 1;
    c.ignition_on = 1;
    esim_load_preset(sim, "subaru_impreza_wrx");
    check(esim_get_engine_info(sim, &info) && info.cylinders == 4 && info.forward_gears == 5 && info.max_power_hp > 190 && info.max_power_hp < 230, "the engine says what it is, without waiting");
    points = esim_get_dyno(sim, rpm, nm, 64);
    for (i = 0; i < points; i++)
        most = nm[i] > most ? nm[i] : most;
    check(points > 10 && fabsf(most - info.max_torque_nm) < 1, "and has a dyno curve");
    loud = drive(sim, &c, 1);
    check(loud > 0.01f && loud <= 1, "the game's sound");
    check(esim_set_sound(sim, ESIM_SOUND_REALISTIC), "switch the sound");
    loud = drive(sim, &c, 1);
    esim_get_telemetry(sim, &after);
    check(loud > 0.01f && loud <= 1 && !after.broken && after.cylinder_count == 4, "the realistic sound");
    check(esim_set_sound(sim, ESIM_SOUND_RECORDED) && !esim_set_sound(sim, (esim_sound_t)3), "real recordings, and no fourth sound");
    for (i = 0; i <= 4; i++) {
        esim_set_recordings(sim, i / 4.0f);
        loud = drive(sim, &c, 0.4f);
        esim_get_telemetry(sim, &after);
        check(loud > 0.01f && loud <= 1 && !after.broken, "some of the recordings");
    }
    check(esim_set_sound(sim, ESIM_SOUND_REALISTIC), "and back");
    c.throttle = 0.3f;
    drive(sim, &c, 2);
    esim_get_telemetry(sim, &before);
    length = esim_get_json(sim, json, sizeof json);
    check(length > 100 && length < sizeof json && strlen(json) == length && esim_get_json(sim, json, 10) == length && strlen(json) == 9, "write it as JSON");
    esim_get_json(sim, json, sizeof json);
    check(esim_tune_json(sim, json), "tune it while it runs");
    esim_get_telemetry(sim, &after);
    check(after.rpm > 1500 && fabsf(after.rpm - before.rpm) < 1 && fabsf(after.coolant_c - before.coolant_c) < 1, "it goes on as it was");
    check(!esim_tune_json(sim, "{") && drive(sim, &c, 0.5f) > 0.01f, "wrong parts change nothing");
    check(!esim_dyno_busy(sim), "the dyno knows these parts already");
    number = strstr(json, "\"compression\":");
    number = number ? strpbrk(number, "0123456789") : NULL;
    check(number && *number == '8', "it has a compression of 8");
    if (number)
        *number = '9';
    check(esim_tune_json(sim, json) && esim_dyno_busy(sim), "with more compression it has to measure again");
    for (start = time(NULL); esim_dyno_busy(sim) && time(NULL) - start < 60;)
        points = esim_get_dyno(sim, rpm, nm, 64);
    points = esim_get_dyno(sim, rpm, nm, 64);
    for (i = 0, other = 0; i < points; i++)
        other = nm[i] > other ? nm[i] : other;
    check(!esim_dyno_busy(sim) && other > most * 0.8f && other < most * 1.2f && fabsf(other - most) > 0.1f, "and then it has a curve of its own");
    c.gear = 2;
    drive(sim, &c, 0.5f);
    check(esim_get_gear(sim) == 2, "it says its gear");
}

/* Metres per second after six seconds of full gas in this gear, from a standstill. */
static float pulls_away(const char *name, int gear, int automatic, float gas, esim_torque_mode_t mode) {
    esim_handle_t *sim = esim_create(RATE);
    esim_controls_t c;
    esim_telemetry_t t;
    esim_engine_info_t info;
    float speed = 0;
    int i;
    memset(&c, 0, sizeof c);
    c.condition = 1;
    c.ignition_on = 1;
    c.gear = gear;
    c.automatic = automatic;
    esim_load_preset(sim, name);
    esim_set_torque_mode(sim, mode);
    esim_get_engine_info(sim, &info);
    for (i = 0; i < 840; i++) {
        c.throttle = i < 120 ? 0.0f : gas;
        c.clutch_pedal = i < 120 && !automatic ? 1.0f : 0.0f;
        c.car_speed_mps = speed;
        esim_set_controls(sim, &c);
        esim_step_physics(sim, 1 / 120.0f);
        esim_get_telemetry(sim, &t);
        speed += t.wheel_torque_nm / info.wheel_radius_m / info.car_mass_kg / 120;
    }
    esim_destroy(sim);
    return speed;
}

/* No car may get stuck at walking pace, whichever way it goes. */
static void both_ways(void) {
    uint32_t i;
    int how, fine = 1;
    for (i = 0; i < esim_preset_count(); i++)
        for (how = 0; how < 8; how++) {
            const char *name = esim_preset_name(i);
            const int automatic = how & 1;
            const float gas = how & 2 ? 0.5f : 1.0f;
            const esim_torque_mode_t mode = how & 4 ? ESIM_TORQUE_GUNKRIDE_PRESET : ESIM_TORQUE_CFD_CALIBRATED;
            const float on = pulls_away(name, 1, automatic, gas, mode), back = pulls_away(name, -1, automatic, gas, mode);
            if (on < 4 || back > -4) {
                printf("%s, automatic %d, gas %.1f, mode %d: %.1f m/s forwards, %.1f in reverse\n", name, automatic, gas, mode, on, back);
                fine = 0;
            }
        }
    check(fine, "every car pulls away, forwards and in reverse");
}

/* How much the rest of the car adds at this speed. */
static float car_heard(float speed, float tyres, float gears, float slip, float wind) {
    esim_handle_t *with = esim_create(RATE), *without = esim_create(RATE);
    esim_controls_t c;
    float a[800], b[800], most = 0;
    int i, k;
    memset(&c, 0, sizeof c);
    c.condition = 1;
    c.ignition_on = 1;
    c.throttle = 0.3f;
    c.car_speed_mps = speed;
    esim_load_preset(with, "nissan_primera");
    esim_load_preset(without, "nissan_primera");
    esim_set_tyre_sound(with, tyres);
    esim_set_gear_sound(with, gears);
    esim_set_wind_sound(with, wind);
    esim_set_tyre_slip(with, slip);
    for (i = 0; i < 90; i++) {
        c.gear = speed == 0 ? 0 : i < 40 ? 2 : 3;
        esim_set_controls(with, &c);
        esim_set_controls(without, &c);
        esim_step_physics(with, 1 / 60.0f);
        esim_step_physics(without, 1 / 60.0f);
        esim_render_audio(with, a, RATE / 60);
        esim_render_audio(without, b, RATE / 60);
        for (k = 0; k < RATE / 60; k++)
            most = fabsf(a[k] - b[k]) > most ? fabsf(a[k] - b[k]) : most;
    }
    esim_destroy(with);
    esim_destroy(without);
    return most;
}

/* The turbo is a layer of its own: off, nothing changes, and an engine without one never hears it. */
static float turbo_heard(const char *name, float loudness, float screamer) {
    esim_handle_t *with = esim_create(RATE), *without = esim_create(RATE);
    esim_controls_t c;
    float a[800], b[800], most = 0;
    int i, k;
    memset(&c, 0, sizeof c);
    c.condition = 1;
    c.ignition_on = 1;
    c.gear = 3;
    c.car_speed_mps = 30;
    esim_load_preset(with, name);
    esim_load_preset(without, name);
    esim_set_turbo_sound(with, loudness);
    esim_set_screamer(with, screamer);
    esim_set_turbo_sound(without, 0);
    for (i = 0; i < 240; i++) {
        c.throttle = i < 180 ? 1.0f : 0.0f;
        esim_set_controls(with, &c);
        esim_set_controls(without, &c);
        esim_step_physics(with, 1 / 60.0f);
        esim_step_physics(without, 1 / 60.0f);
        esim_render_audio(with, a, RATE / 60);
        esim_render_audio(without, b, RATE / 60);
        for (k = 0; k < RATE / 60; k++)
            most = fabsf(a[k] - b[k]) > most ? fabsf(a[k] - b[k]) : most;
    }
    esim_destroy(with);
    esim_destroy(without);
    return most;
}

/* How far both ears together are from the mono sound, and how far they are from each other. */
static void stereo_heard(esim_sound_t sound, float *off_mono, float *apart) {
    esim_handle_t *one = esim_create(RATE), *two = esim_create(RATE);
    esim_controls_t c;
    float mono[800], left[800], right[800];
    int i, k;
    memset(&c, 0, sizeof c);
    c.condition = 1;
    c.ignition_on = 1;
    c.gear = 3;
    c.car_speed_mps = 30;
    *off_mono = *apart = 0;
    esim_set_sound(one, sound);
    esim_set_sound(two, sound);
    esim_load_preset(one, "mitsubishi_lancer_evo");
    esim_load_preset(two, "mitsubishi_lancer_evo");
    for (i = 0; i < 180; i++) {
        c.throttle = i < 120 ? 1.0f : 0.0f;
        esim_set_controls(one, &c);
        esim_set_controls(two, &c);
        esim_step_physics(one, 1 / 60.0f);
        esim_step_physics(two, 1 / 60.0f);
        esim_render_audio(one, mono, RATE / 60);
        esim_render_audio_stereo(two, left, right, RATE / 60);
        for (k = 0; k < RATE / 60; k++) {
            const float off = fabsf((left[k] + right[k]) / 2 - mono[k]), far = fabsf(left[k] - right[k]);
            *off_mono = off > *off_mono ? off : *off_mono;
            *apart = far > *apart ? far : *apart;
        }
    }
    esim_destroy(one);
    esim_destroy(two);
}

/* Share of the last bangs of all cylinders that failed. */
static float failed_share(esim_handle_t *sim, const esim_controls_t *c) {
    esim_cyl_telemetry_t cylinders[16];
    uint32_t i, count;
    int k, bad = 0, all = 0;
    for (k = 0; k < 60; k++) {
        drive(sim, c, 0.05f);
        count = esim_get_cylinders(sim, cylinders, 16);
        for (i = 0; i < count; i++, all++)
            bad += cylinders[i].bang < 0.5f;
    }
    return (float)bad / (float)all;
}

/* How loud the turbo is just after the pedal goes up, on an engine that let its air out a few times before it was
   loaded again. The sound counts those times and has to notice that the count starts over. */
static float vent_heard(int before, int reset) {
    esim_handle_t *with = esim_create(RATE), *without = esim_create(RATE);
    esim_controls_t c;
    float a[BLOCK], b[BLOCK], most = 0;
    int i, k, round;
    memset(&c, 0, sizeof c);
    c.condition = 1;
    c.ignition_on = 1;
    c.gear = 3;
    c.car_speed_mps = 30;
    esim_load_preset(with, "mitsubishi_lancer_evo");
    esim_load_preset(without, "mitsubishi_lancer_evo");
    esim_set_turbo_sound(with, 1);
    esim_set_turbo_sound(without, 0);
    for (round = 0; round <= before; round++) {
        if (before && round == before) {
            if (reset) {
                esim_reset_state(with, 1);
                esim_reset_state(without, 1);
            } else {
                esim_load_preset(with, "mitsubishi_lancer_evo");
                esim_load_preset(without, "mitsubishi_lancer_evo");
            }
        }
        for (i = 0; i < 300; i++) {
            c.throttle = i < 240 ? 1.0f : 0.0f;
            esim_set_controls(with, &c);
            esim_set_controls(without, &c);
            esim_step_physics(with, 1 / 120.0f);
            esim_step_physics(without, 1 / 120.0f);
            esim_render_audio(with, a, BLOCK);
            esim_render_audio(without, b, BLOCK);
            /* A little after the pedal, because the whistle of the shaft is quieter by then. */
            for (k = 0; k < BLOCK && round == before && i >= 242; k++)
                most = fabsf(a[k] - b[k]) > most ? fabsf(a[k] - b[k]) : most;
        }
    }
    esim_destroy(with);
    esim_destroy(without);
    return most;
}

/* The brake in neutral is that of a dyno: it holds every engine back, and lets go before one stalls. */
static void brake_in_neutral(void) {
    uint32_t i;
    int how, k, fine = 1, holds = 1, stalls = 1;
    for (i = 0; i < esim_preset_count(); i++)
        for (how = 0; how < 4; how++) {
            esim_handle_t *sim = esim_create(RATE);
            esim_controls_t c;
            esim_telemetry_t t;
            esim_engine_info_t info;
            float least = 1e9f;
            memset(&c, 0, sizeof c);
            c.condition = 1;
            c.ignition_on = 1;
            c.automatic = how & 1;
            esim_load_preset(sim, esim_preset_name(i));
            esim_set_torque_mode(sim, how & 2 ? ESIM_TORQUE_GUNKRIDE_PRESET : ESIM_TORQUE_CFD_CALIBRATED);
            esim_get_engine_info(sim, &info);
            for (k = 0; k < 1200; k++) {
                /* Idling, idling with the brake, also at full gas, and the gas gone with the brake still on. */
                c.brake = k >= 120 ? 1.0f : 0.0f;
                c.throttle = k >= 480 && k < 840 ? 1.0f : 0.0f;
                esim_set_controls(sim, &c);
                esim_step_physics(sim, 1 / 120.0f);
                esim_get_telemetry(sim, &t);
                if (t.stalled)
                    fine = 0;
                if (k >= 120 && t.rpm < least)
                    least = t.rpm;
                if (k >= 720 && k < 840 && t.rpm > info.idle_rpm * 1.3f)
                    holds = 0;
            }
            if (t.stalled || least < info.idle_rpm * 0.6f) {
                printf("%s, way %d: down to %.0f rpm, idles at %.0f\n", esim_preset_name(i), how, least, info.idle_rpm);
                fine = 0;
            }
            /* A load is something else, and more than the engine can turn. */
            c.brake = 0;
            c.road_load_nm = 3000;
            c.automatic = 0;
            esim_set_controls(sim, &c);
            esim_step_physics(sim, 0.2f);
            esim_step_physics(sim, 0.2f);
            esim_get_telemetry(sim, &t);
            stalls = stalls && t.stalled;
            esim_destroy(sim);
        }
    check(fine, "the brake in neutral stalls no engine");
    check(holds, "it holds them back, also at full gas");
    check(stalls, "a load that is too much still stalls them");
}

/* One cylinder whose pipes meet in rooms so small that the gas sums can't go right. */
static const char *const WILD =
    "engine 0.08 0.08 1.6 9 0\nvalves 342 588 128 380 8 7\nsound 0.3 0.2 0.07 0.25 1 1\nrevs 900 6000 2000 3000\n"
    "cyl 0 1\nair 100000 300\nvol 0.00001 300 0\nvol 0.00001 900 0\ngap 0 1 1 12\n"
    "pipe 0.3 9 320 0.02 0 v1 i0\npipe 0.4 8 900 0.02 0 e0 v2\npipe 1 14 700 0.02 0 v2 o0\nout 1\n";

static void wild_engine(void) {
    esim_handle_t *sim = esim_create(RATE);
    esim_controls_t c;
    esim_telemetry_t t;
    float sound[BLOCK];
    int i, k, again = 0, silent = 1;
    memset(&c, 0, sizeof c);
    c.condition = 1;
    c.ignition_on = 1;
    c.throttle = 1;
    check(esim_load_recipe(sim, WILD), "parts that are too wild load");
    esim_set_controls(sim, &c);
    for (i = 0; i < 600; i++) {
        esim_get_telemetry(sim, &t);
        k = t.broken;
        esim_step_physics(sim, 1 / 120.0f);
        esim_get_telemetry(sim, &t);
        again += k && !t.broken;
        esim_render_audio(sim, sound, BLOCK);
        for (k = 0; k < BLOCK; k++)
            silent = silent && isfinite(sound[k]) && (i < 300 || fabsf(sound[k]) < 0.01f);
    }
    esim_get_telemetry(sim, &t);
    printf("       it started again %d times\n", again);
    check(t.broken && silent && again >= 1 && again <= 3, "they go wrong, start again a few times and then stay silent");
    check(esim_load_preset(sim, "nissan_primera"), "another engine loads after that");
    c.throttle = 0;
    check(drive(sim, &c, 1) > 0.01f, "and plays");
    esim_get_telemetry(sim, &t);
    check(!t.broken, "and is not broken");
    esim_destroy(sim);
}

/* What an engine keeps when its parts change, and what it can't. */
static void other_parts(void) {
    static char race[65536], jeep[65536];
    esim_handle_t *sim = esim_create(RATE);
    esim_controls_t c;
    esim_telemetry_t t;
    char *top;
    int gears;
    memset(&c, 0, sizeof c);
    c.condition = 1;
    c.automatic = 1;
    esim_load_preset(sim, "jeep_willys");
    esim_get_json(sim, jeep, sizeof jeep);
    esim_load_preset(sim, "red_bull_rb1");
    esim_get_json(sim, race, sizeof race);
    /* Its loudness isn't known, so it has to be worked out, once. */
    top = strstr(race, "\"real_top\": ");
    check(top != NULL, "the loudness is in the JSON");
    if (!top)
        return;
    top += 12;
    *top++ = '0';
    while (*top && *top != ',' && *top != '\n')
        *top++ = ' ';
    check(esim_load_json(sim, race) && esim_set_sound(sim, ESIM_SOUND_REALISTIC), "an engine of unknown loudness plays");
    esim_get_json(sim, race, sizeof race);
    top = strstr(race, "\"real_top\": ");
    check(top && strtod(top + 12, NULL) > 0, "and keeps what was worked out");
    /* Off with the key. */
    drive(sim, &c, 0.5f);
    check(esim_tune_json(sim, race), "other parts while it is off");
    c.ignition_on = 1;
    drive(sim, &c, 0.5f);
    esim_get_telemetry(sim, &t);
    check(t.stalled, "it still waits for the starter");
    c.starter = 1;
    drive(sim, &c, 1.5f);
    c.starter = 0;
    c.gear = 1;
    c.throttle = 0.5f;
    c.car_speed_mps = 90;
    drive(sim, &c, 4);
    check(esim_get_gear(sim) > 3, "it drives in a high gear");
    /* The Jeep with only its first two gears. */
    top = strstr(jeep, "\"ratios\": [");
    for (gears = 0; top && *top != ']'; top++)
        if ((*top == ',' && ++gears >= 2) || (gears >= 2 && *top != '\n'))
            *top = ' ';
    check(esim_tune_json(sim, jeep) && esim_get_gear(sim) == 2, "a box with fewer gears has no higher one in");
    check(drive(sim, &c, 0.5f) > 0.01f && esim_get_gear(sim) == 2, "and drives on in its last one");
    esim_destroy(sim);
}

int main(void) {
    esim_handle_t *sim = esim_create(RATE);
    esim_controls_t c;
    esim_telemetry_t t;
    esim_cyl_telemetry_t cylinders[16];
    esim_pipe_summary_t pipes[64];
    float pressure[256], velocity[256], loud, off, apart;
    int sound;

    check(sim != NULL, "create");
    both_ways();
    brake_in_neutral();
    wild_engine();
    other_parts();
    loud = vent_heard(0, 0);
    off = vent_heard(4, 0);
    apart = vent_heard(4, 1);
    printf("       a vent: %.3f, after another engine %.3f, after a reset %.3f\n", loud, off, apart);
    check(loud > 0.05f && off > loud / 2 && apart > loud / 2, "the turbo lets its air out right after a swap and a reset");
    loud = turbo_heard("mitsubishi_lancer_evo", 0.6f, 0);
    check(loud > 0.01f && loud < 0.5f, "the turbo is heard");
    check(turbo_heard("mitsubishi_lancer_evo", 0, 0) == 0 && turbo_heard("nissan_primera", 1, 0) == 0, "and leaves the engine alone");
    loud = turbo_heard("mitsubishi_lancer_evo", 0, 1);
    check(loud > 0.05f && turbo_heard("nissan_primera", 0, 1) == 0 && turbo_heard("mercedes_c180_kompressor", 0, 1) == 0, "only a turbo has a screamer pipe");
    for (sound = ESIM_SOUND_GAME; sound <= ESIM_SOUND_RECORDED; sound++) {
        stereo_heard((esim_sound_t)sound, &off, &apart);
        printf("sound %d: %.4f off mono, ears %.3f apart\n", sound, off, apart);
        check(off < 0.06f, "both ears together are the mono sound");
        check(sound == ESIM_SOUND_GAME ? apart < 0.2f : apart > 0.05f, "the ears hear different things");
    }
    esim_set_sound(sim, ESIM_SOUND_RECORDED);
    esim_load_preset(sim, "red_bull_rb1");
    for (sound = ESIM_PLACE_TUNNEL; sound >= ESIM_PLACE_STREET; sound--) {
        static float block[RATE / 2];
        int k, fine = 1;
        check(esim_set_place(sim, (esim_place_t)sound), "another place");
        esim_step_physics(sim, 0.02f);
        esim_render_audio(sim, block, RATE / 2);
        for (k = 0; k < RATE / 2; k++)
            fine = fine && block[k] >= -1 && block[k] <= 1;
        check(fine, "it plays there");
    }
    check(!esim_set_place(sim, (esim_place_t)9), "a place that isn't there is refused");
    esim_set_sound(sim, ESIM_SOUND_GAME);
    check(car_heard(20, 0, 0, 2, 0) == 0, "without the rest of the car nothing changes");
    check(car_heard(0, 1, 1, 0, 0) < 0.001f, "it is silent when it stands still");
    check(car_heard(20, 0.6f, 0.6f, 0, 0) > 0.01f && car_heard(20, 1, 1, 0, 0) < 0.4f, "gears and tyres are heard");
    check(car_heard(20, 0.6f, 0, 0, 0) > 0.005f && car_heard(20, 0, 0.6f, 0, 0) > 0.0005f, "each has its own loudness");
    check(car_heard(30, 0, 0, 0, 0.6f) > 0.003f && car_heard(0, 0, 0, 0, 1) < 0.001f, "the wind has its own loudness");
    check(car_heard(20, 0.6f, 0.6f, 1.5f, 0) > car_heard(20, 0.6f, 0.6f, 0, 0), "tyres that slide are louder");
    check(esim_create(0) == NULL, "no sample rate gives no handle");
    check(!esim_load_preset(sim, "no_such_engine"), "an unknown preset is refused");
    check(!esim_load_json(sim, "{ not json"), "broken JSON is refused");
    check(!esim_load_json(sim, "{\"block\":{\"bore\":-1}}"), "an impossible engine is refused");
    check(!esim_load_recipe(sim, "hello"), "a broken recipe is refused");
    check(esim_load_preset(sim, "subaru_impreza_wrx"), "load a preset");

    memset(&c, 0, sizeof c);
    c.condition = 1;
    c.ignition_on = 1;
    loud = drive(sim, &c, 1.5f);
    esim_get_telemetry(sim, &t);
    printf("       idle %.0f rpm, loudest %.2f\n", t.rpm, loud);
    check(loud > 0.01f && loud <= 1, "it sounds at idle");
    check(!t.stalled && t.rpm > 700 && t.rpm < 1100, "it idles");
    check(t.cylinder_count == 4 && t.pipe_count == 13, "it has 4 cylinders and 13 pipes");
    check(esim_get_cylinders(sim, cylinders, 16) == 4 && cylinders[0].pressure_pa > 0, "cylinders can be read");
    check(esim_get_pipe_summaries(sim, pipes, 64) == 13 && pipes[0].end_b_kind == 'i', "pipes can be read");
    check(esim_get_pipe_cells(sim, 0, pressure, velocity, 256) == pipes[0].cell_count && pressure[0] > 1e4f, "cells can be read");
    check(esim_get_pipe_cells(sim, 99, pressure, velocity, 256) == 0, "a pipe that isn't there has no cells");

    c.throttle = 1;
    drive(sim, &c, 3);
    esim_get_telemetry(sim, &t);
    check(t.rpm > 6500 && t.rpm < 7800, "full gas in neutral ends at the limiter");
    c.gear = 3;
    c.car_speed_mps = 20;
    drive(sim, &c, 4);
    esim_get_telemetry(sim, &t);
    printf("       third gear: %.0f rpm, %.0f Nm, %.2f bar, %.0f Nm at the wheels\n", t.rpm, t.shaft_torque_nm, t.boost_bar, t.wheel_torque_nm);
    check(fabsf(t.rpm - 20 / 0.33f * 9 * 9.5493f) < 60, "the clutch holds the engine at the speed of the wheels");
    check(t.boost_bar > 0.7f && t.wheel_torque_nm > 1000, "it pulls with boost");
    off = failed_share(sim, &c);
    c.extra_misfire = 0.4f;
    apart = failed_share(sim, &c);
    printf("       %.0f%% of the bangs fail, %.0f%% with misfires\n", 100 * off, 100 * apart);
    check(off < 0.05f && apart > 0.25f && apart < 0.55f, "one can see which bangs fail");
    c.extra_misfire = 0;

    c.gear = 0;
    c.throttle = 0;
    c.car_speed_mps = 0;
    c.ignition_on = 0;
    drive(sim, &c, 6); /* It only has its drag to slow it down, like in Gunkride. */
    esim_get_telemetry(sim, &t);
    check(t.stalled && t.rpm < 50, "without ignition it stops");
    c.ignition_on = 1;
    drive(sim, &c, 1);
    esim_get_telemetry(sim, &t);
    check(t.stalled, "it stays off without the starter");
    c.starter = 1;
    drive(sim, &c, 1.5f);
    esim_get_telemetry(sim, &t);
    check(!t.stalled && t.rpm > 700, "the starter starts it");
    check(esim_load_preset(sim, "bread_bull") && drive(sim, &c, 0.5f) > 0, "swap the engine while it plays");
    esim_get_telemetry(sim, &t);
    check(t.cylinder_count == 10 && !t.broken, "the new one has 10 cylinders");
    check(!esim_load_plan(sim, "{\"shape\":") && !esim_load_plan(sim, "[]"), "a broken plan is refused");
    check(esim_load_plan(sim, "{\"cylinders\":3,\"bore_mm\":80,\"stroke_mm\":80}"), "an engine of one's own from a few choices");
    check(drive(sim, &c, 0.5f) > 0, "it sounds");
    esim_get_telemetry(sim, &t);
    check(t.cylinder_count == 3 && !t.broken, "it has the 3 cylinders");
    {
        static char kept[20000];
        const uint32_t length = esim_get_json(sim, kept, sizeof kept);
        check(length > 0 && length < sizeof kept && strstr(kept, "\"real_top\": 0.0") == NULL && esim_load_json(sim, kept), "its JSON has all that was worked out");
    }
    extras(sim);
    esim_destroy(sim);
    esim_destroy(NULL);
    printf(failed ? "%d failed\n" : "all fine\n", failed);
    return failed != 0;
}
