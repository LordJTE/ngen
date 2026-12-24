/* The least a game needs to do: load an engine, drive it, and play what it renders.
 *
 *     minimal_c_host [preset] [sound.wav]
 *
 * A real game calls esim_step_physics() from its own loop and esim_render_audio() from its audio
 * callback. The two may run at the same time. Here they take turns, and the sound goes to a file. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ngen/engine_sim.h"

#define RATE 48000
#define STEPS 120 /* A second, like the drivetrain inside. */

static void wav_header(FILE *file, uint32_t samples) {
    const uint32_t bytes = samples * 2, riff = bytes + 36, format = 16, rate = RATE, a_second = RATE * 2;
    const uint16_t pcm = 1, channels = 1, block = 2, bits = 16;
    fwrite("RIFF", 1, 4, file), fwrite(&riff, 4, 1, file), fwrite("WAVEfmt ", 1, 8, file);
    fwrite(&format, 4, 1, file), fwrite(&pcm, 2, 1, file), fwrite(&channels, 2, 1, file);
    fwrite(&rate, 4, 1, file), fwrite(&a_second, 4, 1, file), fwrite(&block, 2, 1, file), fwrite(&bits, 2, 1, file);
    fwrite("data", 1, 4, file), fwrite(&bytes, 4, 1, file);
}

int main(int count, char **words) {
    const char *preset = count > 1 ? words[1] : "subaru_impreza_wrx", *path = count > 2 ? words[2] : "engine.wav";
    const int seconds = 8;
    const float mass = 1250, wheel_radius = 0.33f;
    float speed = 0, sound[RATE / STEPS];
    int i, k;
    FILE *file;
    esim_controls_t controls;
    esim_telemetry_t now;
    esim_handle_t *engine = esim_create(RATE);

    if (!engine || !esim_load_preset(engine, preset)) {
        fprintf(stderr, "no engine called %s\n", preset);
        return 1;
    }
    if (!(file = fopen(path, "wb"))) {
        fprintf(stderr, "can't write %s\n", path);
        return 1;
    }
    wav_header(file, (uint32_t)(RATE * seconds));

    memset(&controls, 0, sizeof controls);
    controls.ignition_on = 1;
    controls.condition = 1;
    controls.automatic = 1; /* It picks the gear. Gear only says forwards, neutral or back. */

    for (i = 0; i < seconds * STEPS; i++) {
        /* A second of idling, full gas, and off it again. */
        controls.gear = i > STEPS;
        controls.throttle = i > STEPS && i < 6 * STEPS ? 1.0f : 0.0f;
        controls.car_speed_mps = speed;
        esim_set_controls(engine, &controls);
        esim_step_physics(engine, 1.0f / STEPS);
        esim_get_telemetry(engine, &now);

        /* This part is the game's: whatever its car does with the torque at the wheels. */
        speed += (now.wheel_torque_nm / wheel_radius - 0.42f * speed * speed) / mass / STEPS;
        if (speed < 0)
            speed = 0;

        esim_render_audio(engine, sound, RATE / STEPS);
        for (k = 0; k < RATE / STEPS; k++) {
            const int16_t sample = (int16_t)(sound[k] * 32767);
            fwrite(&sample, 2, 1, file);
        }
        if (i % STEPS == STEPS - 1)
            printf("%d s  %5.0f rpm  %4.0f Nm  %.2f bar  %3.0f km/h\n", i / STEPS + 1, now.rpm, now.shaft_torque_nm, now.boost_bar, speed * 3.6f);
    }
    fclose(file);
    esim_destroy(engine);
    printf("Wrote %s\n", path);
    return 0;
}
