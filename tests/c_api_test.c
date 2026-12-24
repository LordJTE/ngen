/* Drives an engine through the C functions only, linked against the shared library. */
#include <math.h>
#include <stdio.h>
#include <string.h>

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

int main(void) {
    esim_handle_t *sim = esim_create(RATE);
    esim_controls_t c;
    esim_telemetry_t t;
    esim_cyl_telemetry_t cylinders[16];
    esim_pipe_summary_t pipes[64];
    float pressure[256], velocity[256], loud;

    check(sim != NULL, "create");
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
    esim_destroy(sim);
    esim_destroy(NULL);
    printf(failed ? "%d failed\n" : "all fine\n", failed);
    return failed != 0;
}
