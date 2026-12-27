#ifndef NGEN_ENGINE_SIM_H
#define NGEN_ENGINE_SIM_H

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
  #ifdef NGEN_CORE_EXPORTS
    #define NGEN_API __declspec(dllexport)
  #elif defined(NGEN_CORE_SHARED)
    #define NGEN_API __declspec(dllimport)
  #else
    #define NGEN_API
  #endif
#else
  #if defined(NGEN_CORE_EXPORTS) && __GNUC__ >= 4
    #define NGEN_API __attribute__((visibility("default")))
  #else
    #define NGEN_API
  #endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Threads: one thread owns a handle, and only that one may call the functions below with it. The two that render,
   esim_render_audio() and esim_render_audio_stereo(), are the exception: one other thread may call one of them at
   the same time, and never waits for the owner. Stop that thread before esim_destroy(). Different handles have
   nothing to do with each other. The esim_preset_*() functions need no handle and may be called from anywhere. */
typedef struct esim_handle esim_handle_t;

typedef enum esim_torque_mode {
    ESIM_TORQUE_CFD_CALIBRATED = 0,
    ESIM_TORQUE_GUNKRIDE_PRESET = 1
} esim_torque_mode_t;

typedef struct esim_controls {
    float throttle;        /* 0.0 .. 1.0 */
    float brake;           /* 0.0 .. 1.0. In neutral it is the brake of a dyno: it holds the engine
                              back, and lets go at idle. In gear only an automatic looks at it */
    float clutch_pedal;    /* 0.0 = released/engaged, 1.0 = pressed/disengaged */
    float clutch_kick;     /* 0.0 .. 1.0 */
    float seat_blend;      /* 0.0 = outside/exhaust, 1.0 = driver cabin */
    float car_speed_mps;   /* Vehicle speed for intercooler/radiator airflow */
    float road_load_nm;    /* Load on the flywheel in neutral, which can stall it (0 when using the
                              built-in gearbox) */
    int32_t gear;          /* -1 = R, 0 = N, 1..N = forward gears */
    uint8_t automatic;     /* 1 = automatic torque converter, 0 = manual clutch */
    uint8_t ignition_on;   /* 1 = on, 0 = kill engine */
    uint8_t starter;       /* 1 = crank starter */
    uint8_t antilag;       /* 1 = allow antilag */
    uint8_t handbrake;     /* 1 = handbrake engaged */
    float condition;       /* 0.0 .. 1.0 engine health */
    float radiator_damage; /* 0.0 .. 1.0 */
    float extra_misfire;   /* 0.0 .. 1.0 */
} esim_controls_t;

typedef struct esim_cyl_telemetry {
    float crank_deg;       /* 0..720 relative to firing TDC, 0..360 in a two stroke */
    float piston_norm;     /* 0.0 = BDC, 1.0 = TDC */
    float intake_lift;     /* 0.0 .. 1.0 normalized valve lift */
    float exhaust_lift;    /* 0.0 .. 1.0 normalized valve lift */
    float pressure_pa;     /* Cylinder gas pressure */
    float temp_k;          /* Cylinder gas temperature */
    float volume_m3;       /* Instantaneous cylinder volume */
    float burnt_frac;      /* 0.0 .. 1.0 Wiebe burn fraction */
    float bang;            /* How well its last charge burns: about 1, near 0 after a misfire */
} esim_cyl_telemetry_t;

typedef struct esim_pipe_summary {
    uint32_t cell_count;
    float length_m;
    float area_m2;
    float mean_pressure_pa;
    float mean_velocity_mps;
    char end_a_kind;       /* v, i, e, or o */
    char end_b_kind;
    int32_t end_a_index;
    int32_t end_b_index;
} esim_pipe_summary_t;

typedef struct esim_telemetry {
    float rpm;
    float shaft_torque_nm;
    float wheel_torque_nm;
    float cfd_torque_nm;
    float boost_bar;           /* Manifold boost above 1 atm (post-throttle) */
    float turbo_pressure_bar;  /* Pre-throttle compressor pressure */
    float manifold_kpa;
    float afr;
    float air_gps;             /* Grams of air per second */
    float coolant_c;
    float oil_c;
    float exhaust_c;
    float intercooler_c;
    float crank_angle_deg;     /* Master crank angle [0, 720) */
    uint8_t stalled;
    uint8_t cranking;
    uint8_t spark_on;
    uint8_t on_limiter;
    uint8_t antilag_active;
    uint8_t broken;            /* 1 if CFD solver hit non-finite state. It starts again by itself. When
                                  that doesn't help it stays silent, and this stays 1, until another engine
                                  or sound is loaded */
    float pop_flash;           /* 0..1 exhaust backfire visual intensity */
    float bov_flash;           /* 0..1 BOV/flutter event intensity */
    uint8_t bov_chattering;
    uint32_t cylinder_count;
    uint32_t pipe_count;
    float audio_loudness;
} esim_telemetry_t;

typedef enum esim_sound {
    ESIM_SOUND_GAME = 0,       /* As in the game Gunkride */
    ESIM_SOUND_REALISTIC = 1,  /* Closer to a real car, for a little more work */
    ESIM_SOUND_RECORDED = 2    /* That one, played through recordings of a real pipe and street. Credit
                                  their makers when you share it, see CREDITS.md */
} esim_sound_t;

typedef enum esim_place {
    ESIM_PLACE_STREET = 0,
    ESIM_PLACE_GARAGE = 1,
    ESIM_PLACE_TUNNEL = 2
} esim_place_t;

typedef struct esim_engine_info {
    float idle_rpm;
    float redline_rpm;
    float litres;
    float max_boost_bar;       /* 0 without a turbo */
    float max_torque_nm;       /* At the flywheel */
    float max_torque_rpm;
    float max_power_hp;
    float max_power_rpm;
    float car_mass_kg;         /* A fitting weight for the car around it */
    float wheel_radius_m;      /* What its gears are made for */
    int32_t cylinders;
    int32_t forward_gears;
} esim_engine_info_t;

/* The built in engines, for a menu. NULL past the last one. */
NGEN_API uint32_t esim_preset_count(void);
NGEN_API const char* esim_preset_name(uint32_t index);   /* For esim_load_preset() */
NGEN_API const char* esim_preset_title(uint32_t index);  /* For people */

NGEN_API esim_handle_t* esim_create(float sample_rate_hz);
NGEN_API void esim_destroy(esim_handle_t* ctx);

NGEN_API int esim_load_preset(esim_handle_t* ctx, const char* preset_name);
NGEN_API int esim_load_json(esim_handle_t* ctx, const char* json_utf8);
/* An engine of one's own from a few choices, such as {"shape":"v90","cylinders":8,"bore_mm":101}. What you leave out
   gets its usual value, and what can't be is put right. Takes a second or two, because its loudness has to be worked
   out. Keep what esim_get_json() then gives, and esim_load_json() has the same engine at once. */
NGEN_API int esim_load_plan(esim_handle_t* ctx, const char* plan_json_utf8);
NGEN_API int esim_load_recipe(esim_handle_t* ctx, const char* recipe_utf8);
/* Other parts in the engine that runs now. It keeps its revs, heat and gear. */
NGEN_API int esim_tune_json(esim_handle_t* ctx, const char* json_utf8);
/* Writes the engine as JSON, ready to change and to load again. Returns the length without the final
   zero, also when that is more than fits in size. */
NGEN_API uint32_t esim_get_json(esim_handle_t* ctx, char* out_utf8, uint32_t size);
/* Can be changed while it plays, and fades over. */
NGEN_API int esim_set_sound(esim_handle_t* ctx, esim_sound_t sound);
/* Where the car is, for ESIM_SOUND_RECORDED. The echoes are those of a real place. Fades over too. */
NGEN_API int esim_set_place(esim_handle_t* ctx, esim_place_t place);
/* How much of the recordings is heard in ESIM_SOUND_RECORDED, from 0 to 1 (the usual). At 0 it sounds
   like the realistic one. Slides evenly, so it can follow a slider. */
NGEN_API void esim_set_recordings(esim_handle_t* ctx, float share);
/* How loud the turbo or supercharger is beside the engine: its whistle or whine, and the air it lets out. From 0 to 1, and usually
   0.6. The sound of the engine itself stays the same. */
NGEN_API void esim_set_turbo_sound(esim_handle_t* ctx, float loudness);
/* A screamer pipe: what the wastegate lets past the turbo rushes straight out under full boost. How loud, from 0 (no such
   pipe, the usual) to 1. Only engines with a turbo have it, and it changes nothing but the sound. */
NGEN_API void esim_set_screamer(esim_handle_t* ctx, float loudness);
/* How loud the rest of the car is, each from 0 (the usual, because many games have their own) to 1. The tyres
   and the gears are about right beside the engine at 0.6. They follow car_speed_mps, the gear and the torque. */
NGEN_API void esim_set_tyre_sound(esim_handle_t* ctx, float loudness);
NGEN_API void esim_set_gear_sound(esim_handle_t* ctx, float loudness);
NGEN_API void esim_set_wind_sound(esim_handle_t* ctx, float loudness);
/* How much of their grip the tyres use, for their squeal. From about 0.9 they start, and above 1 they slide. */
NGEN_API void esim_set_tyre_slip(esim_handle_t* ctx, float slip);
/* How loud all of it is, from 0 to 1 (the usual), for the many cars of a big world. At 0 esim_render_audio() gives silence
   at once and works out nothing, which is nearly all that an engine costs. It still drives as before, and when it
   is heard again it goes on with the revs that it has then. nearby.hpp beside this file picks the nearest cars. */
NGEN_API void esim_set_heard(esim_handle_t* ctx, float loudness);
/* 1 makes the same sound with less than half the work, for the cars around the player's own: it is a little duller above
   8 kHz, and hardly differs below that, but a V10 near its limiter also gets quieter. 0, the usual, is the full sound. Fades over while it plays. Set it before the
   engine is loaded when you can, because each change starts the sound anew. Rates below 36000 have no lighter one. */
NGEN_API int esim_set_light(esim_handle_t* ctx, int light);
NGEN_API void esim_set_torque_mode(esim_handle_t* ctx, esim_torque_mode_t mode);
NGEN_API void esim_reset_state(esim_handle_t* ctx, int cold_start);

NGEN_API void esim_set_controls(esim_handle_t* ctx, const esim_controls_t* controls);
NGEN_API void esim_step_physics(esim_handle_t* ctx, float dt_sec);
NGEN_API void esim_render_audio(esim_handle_t* ctx, float* mono_out, int32_t frame_count);
/* The same with a left and a right ear, each in its own array: call one of the two, not both. The exhaust, the
   engine and the echoes then come from different sides, as if you stand beside the back of the car. Both ears
   together are what the other one plays. Only the realistic sounds have sides. A game that places the car in
   its own world should keep to mono, or it is placed twice. */
NGEN_API void esim_render_audio_stereo(esim_handle_t* ctx, float* left_out, float* right_out, int32_t frame_count);

NGEN_API int esim_get_engine_info(esim_handle_t* ctx, esim_engine_info_t* out_info);
/* Torque at full gas, held at each speed. Returns how many points there are, at most max_points. */
NGEN_API uint32_t esim_get_dyno(esim_handle_t* ctx, float* out_rpm, float* out_nm, uint32_t max_points);
/* 1 while the dyno still measures the last engine that was loaded or tuned. Until then esim_get_dyno() goes by the
   one before, or by an estimate. */
NGEN_API int esim_dyno_busy(esim_handle_t* ctx);
/* -1 reverse, 0 neutral. What an automatic has picked, too. */
NGEN_API int32_t esim_get_gear(esim_handle_t* ctx);

NGEN_API void esim_get_telemetry(esim_handle_t* ctx, esim_telemetry_t* out_tel);
NGEN_API uint32_t esim_get_cylinders(esim_handle_t* ctx, esim_cyl_telemetry_t* out_cyls, uint32_t max_cyls);
NGEN_API uint32_t esim_get_pipe_summaries(esim_handle_t* ctx, esim_pipe_summary_t* out_pipes, uint32_t max_pipes);
NGEN_API uint32_t esim_get_pipe_cells(esim_handle_t* ctx, uint32_t pipe_index,
                                      float* out_pressure_pa, float* out_velocity_mps, uint32_t max_cells);

#ifdef __cplusplus
}
#endif

#endif /* NGEN_ENGINE_SIM_H */
