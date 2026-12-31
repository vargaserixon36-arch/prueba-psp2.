#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspgu.h>
#include <pspgum.h>
#include <pspdebug.h>
#include <psprtc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

PSP_MODULE_INFO("SombraKronos", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);

#define BUF_WIDTH 512
#define SCR_WIDTH 480
#define SCR_HEIGHT 272
#define TEX_SIZE 64

static unsigned int __attribute__((aligned(16))) g_list[262144];
static unsigned int __attribute__((aligned(16))) g_tex_street[TEX_SIZE * TEX_SIZE];
static unsigned int __attribute__((aligned(16))) g_tex_wall[TEX_SIZE * TEX_SIZE];
static unsigned int __attribute__((aligned(16))) g_tex_prop[TEX_SIZE * TEX_SIZE];

typedef struct {
    float u, v;
    unsigned int color;
    float x, y, z;
} VertexTC;

typedef struct {
    float x, y, z;
    int alive;
    int alerted;
    float hp;
    float attack_cd;
    float hit_flash;
} Enemy;

typedef struct {
    float x, y, z;
    const char *title;
    const char *detail;
    int found;
} Clue;

typedef enum {
    STATE_PLAY = 0,
    STATE_CUTSCENE,
    STATE_CLUE_LOG,
    STATE_VICTORY,
    STATE_GAMEOVER
} GameState;

static volatile int g_running = 1;

static int exit_callback(int arg1, int arg2, void *common) {
    (void)arg1; (void)arg2; (void)common;
    g_running = 0;
    return 0;
}

static int callback_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    int cbid = sceKernelCreateCallback("ExitCallback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}

static int setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, 0);
    if (thid >= 0) sceKernelStartThread(thid, 0, 0);
    return thid;
}

static unsigned int make_abgr(unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    return ((unsigned int)a << 24) | ((unsigned int)b << 16) | ((unsigned int)g << 8) | (unsigned int)r;
}

static void generate_procedural_textures(void) {
    for (int y = 0; y < TEX_SIZE; y++) {
        for (int x = 0; x < TEX_SIZE; x++) {
            /* Calle / asfalto con rejilla y ruido determinista */
            int n = ((x * 73856093) ^ (y * 19349663)) & 15;
            int seam = ((x % 16 == 0) || (y % 16 == 0)) ? -18 : 0;
            int base_s = 56 + n + seam;
            if (base_s < 18) base_s = 18;
            if (base_s > 110) base_s = 110;
            g_tex_street[y * TEX_SIZE + x] = make_abgr((unsigned char)base_s, (unsigned char)(base_s + 4), (unsigned char)(base_s + 12), 255);

            /* Muro de distrito con ladrillos */
            int brick_row = y / 8;
            int bx = (x + (brick_row % 2) * 8) % 16;
            int mortar = (bx == 0 || (y % 8 == 0)) ? 1 : 0;
            unsigned char wr = mortar ? 42 : (unsigned char)(92 + ((x * 13 + y * 7) & 23));
            unsigned char wg = mortar ? 44 : (unsigned char)(84 + ((x * 5 + y * 11) & 19));
            unsigned char wb = mortar ? 52 : (unsigned char)(98 + ((x * 17 + y * 3) & 24));
            g_tex_wall[y * TEX_SIZE + x] = make_abgr(wr, wg, wb, 255);

            /* Accesorios / cajas / pistas */
            int border = (x < 3 || x >= TEX_SIZE - 3 || y < 3 || y >= TEX_SIZE - 3);
            int diag = (((x + y) / 8) % 2 == 0);
            unsigned char pr = border ? 220 : (diag ? 175 : 120);
            unsigned char pg = border ? 185 : (diag ? 130 : 95);
            unsigned char pb = border ? 70  : (diag ? 55  : 45);
            g_tex_prop[y * TEX_SIZE + x] = make_abgr(pr, pg, pb, 255);
        }
    }
}

static void bind_texture(const unsigned int *tex) {
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_REPEAT, GU_REPEAT);
    sceGuTexImage(0, TEX_SIZE, TEX_SIZE, TEX_SIZE, tex);
}

static void draw_box(float cx, float cy, float cz, float sx, float sy, float sz, unsigned int tint) {
    float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;
    float x0 = cx - hx, x1 = cx + hx;
    float y0 = cy - hy, y1 = cy + hy;
    float z0 = cz - hz, z1 = cz + hz;

    VertexTC *v = (VertexTC *)sceGuGetMemory(36 * sizeof(VertexTC));
    int i = 0;

    /* +Z */
    v[i++] = (VertexTC){0, 0, tint, x0, y1, z1};
    v[i++] = (VertexTC){0, 1, tint, x0, y0, z1};
    v[i++] = (VertexTC){1, 1, tint, x1, y0, z1};
    v[i++] = (VertexTC){0, 0, tint, x0, y1, z1};
    v[i++] = (VertexTC){1, 1, tint, x1, y0, z1};
    v[i++] = (VertexTC){1, 0, tint, x1, y1, z1};

    /* -Z */
    v[i++] = (VertexTC){1, 0, tint, x0, y1, z0};
    v[i++] = (VertexTC){1, 1, tint, x0, y0, z0};
    v[i++] = (VertexTC){0, 1, tint, x1, y0, z0};
    v[i++] = (VertexTC){1, 0, tint, x0, y1, z0};
    v[i++] = (VertexTC){0, 1, tint, x1, y0, z0};
    v[i++] = (VertexTC){0, 0, tint, x1, y1, z0};

    /* +X */
    v[i++] = (VertexTC){0, 0, tint, x1, y1, z1};
    v[i++] = (VertexTC){0, 1, tint, x1, y0, z1};
    v[i++] = (VertexTC){1, 1, tint, x1, y0, z0};
    v[i++] = (VertexTC){0, 0, tint, x1, y1, z1};
    v[i++] = (VertexTC){1, 1, tint, x1, y0, z0};
    v[i++] = (VertexTC){1, 0, tint, x1, y1, z0};

    /* -X */
    v[i++] = (VertexTC){1, 0, tint, x0, y1, z1};
    v[i++] = (VertexTC){1, 1, tint, x0, y0, z1};
    v[i++] = (VertexTC){0, 1, tint, x0, y0, z0};
    v[i++] = (VertexTC){1, 0, tint, x0, y1, z1};
    v[i++] = (VertexTC){0, 1, tint, x0, y0, z0};
    v[i++] = (VertexTC){0, 0, tint, x0, y1, z0};

    /* +Y */
    v[i++] = (VertexTC){0, 0, tint, x0, y1, z0};
    v[i++] = (VertexTC){0, 1, tint, x0, y1, z1};
    v[i++] = (VertexTC){1, 1, tint, x1, y1, z1};
    v[i++] = (VertexTC){0, 0, tint, x0, y1, z0};
    v[i++] = (VertexTC){1, 1, tint, x1, y1, z1};
    v[i++] = (VertexTC){1, 0, tint, x1, y1, z0};

    /* -Y */
    v[i++] = (VertexTC){0, 0, tint, x0, y0, z1};
    v[i++] = (VertexTC){0, 1, tint, x0, y0, z0};
    v[i++] = (VertexTC){1, 1, tint, x1, y0, z0};
    v[i++] = (VertexTC){0, 0, tint, x0, y0, z1};
    v[i++] = (VertexTC){1, 1, tint, x1, y0, z0};
    v[i++] = (VertexTC){1, 0, tint, x1, y0, z1};

    sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, 36, 0, v);
}

static void draw_ground_plane(float size, float repeat_uv, unsigned int tint) {
    VertexTC *v = (VertexTC *)sceGuGetMemory(6 * sizeof(VertexTC));
    v[0] = (VertexTC){0.0f, 0.0f, tint, -size, 0.0f, -size};
    v[1] = (VertexTC){0.0f, repeat_uv, tint, -size, 0.0f, size};
    v[2] = (VertexTC){repeat_uv, repeat_uv, tint, size, 0.0f, size};
    v[3] = (VertexTC){0.0f, 0.0f, tint, -size, 0.0f, -size};
    v[4] = (VertexTC){repeat_uv, repeat_uv, tint, size, 0.0f, size};
    v[5] = (VertexTC){repeat_uv, 0.0f, tint, size, 0.0f, -size};
    sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, 6, 0, v);
}

static void draw_2d_rect(float x, float y, float w, float h, unsigned int color) {
    typedef struct {
        unsigned int color;
        float x, y, z;
    } V2D;
    V2D *v = (V2D *)sceGuGetMemory(2 * sizeof(V2D));
    v[0] = (V2D){color, x, y, 0.0f};
    v[1] = (V2D){color, x + w, y + h, 0.0f};
    sceGuDisable(GU_TEXTURE_2D);
    sceGuDrawArray(GU_SPRITES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, 0, v);
    sceGuEnable(GU_TEXTURE_2D);
}

static void draw_cutscene_25d(int scene, float t) {
    /* Cinematica 2.5D: capas con paralaje + viñeta + barra superior/inferior */
    float p1 = sinf(t * 0.8f) * 14.0f;
    float p2 = cosf(t * 1.3f) * 28.0f;

    unsigned int sky = (scene == 0) ? make_abgr(22, 26, 48, 255) : make_abgr(44, 22, 28, 255);
    unsigned int mid = (scene == 0) ? make_abgr(42, 48, 72, 255) : make_abgr(75, 42, 48, 255);
    unsigned int accent = (scene == 0) ? make_abgr(220, 175, 65, 255) : make_abgr(90, 210, 220, 255);

    draw_2d_rect(0, 0, SCR_WIDTH, SCR_HEIGHT, sky);
    /* Siluetas de ciudad (capa 1) */
    for (int i = 0; i < 8; i++) {
        float bx = i * 70.0f + p1 - 30.0f;
        float bh = 70.0f + (i % 3) * 32.0f;
        draw_2d_rect(bx, SCR_HEIGHT - bh - 45.0f, 54.0f, bh, mid);
    }
    /* Emblema / carta central en 2.5D */
    draw_2d_rect(120 + p2 * 0.3f, 68, 240, 134, make_abgr(16, 18, 24, 235));
    draw_2d_rect(124 + p2 * 0.3f, 72, 232, 4, accent);
    draw_2d_rect(124 + p2 * 0.3f, 194, 232, 4, accent);

    /* Letterbox */
    draw_2d_rect(0, 0, SCR_WIDTH, 32, make_abgr(0, 0, 0, 255));
    draw_2d_rect(0, SCR_HEIGHT - 32, SCR_WIDTH, 32, make_abgr(0, 0, 0, 255));
}

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

int main(void) {
    setup_callbacks();
    generate_procedural_textures();

    void *fbp0 = guGetStaticVramBuffer(BUF_WIDTH, SCR_HEIGHT, GU_PSM_8888);
    void *fbp1 = guGetStaticVramBuffer(BUF_WIDTH, SCR_HEIGHT, GU_PSM_8888);
    void *zbp  = guGetStaticVramBuffer(BUF_WIDTH, SCR_HEIGHT, GU_PSM_4444);

    sceGuInit();
    sceGuStart(GU_DIRECT, g_list);
    sceGuDrawBuffer(GU_PSM_8888, fbp0, BUF_WIDTH);
    sceGuDispBuffer(SCR_WIDTH, SCR_HEIGHT, fbp1, BUF_WIDTH);
    sceGuDepthBuffer(zbp, BUF_WIDTH);
    sceGuOffset(2048 - (SCR_WIDTH / 2), 2048 - (SCR_HEIGHT / 2));
    sceGuViewport(2048, 2048, SCR_WIDTH, SCR_HEIGHT);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuFrontFace(GU_CW);
    sceGuEnable(GU_CULL_FACE);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuShadeModel(GU_SMOOTH);
    sceGuFinish();
    sceGuSync(0, 0);

    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);

    SceCtrlData pad, old_pad;
    memset(&old_pad, 0, sizeof(old_pad));
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    /* Estado del juego */
    GameState state = STATE_CUTSCENE;
    int cutscene_id = 0;
    float cutscene_timer = 0.0f;

    float px = 0.0f, py = 0.65f, pz = 11.0f;
    float yaw = 0.0f;
    float hp = 100.0f, stamina = 100.0f;
    float attack_timer = 0.0f;
    float parry_timer = 0.0f;
    float dodge_timer = 0.0f;
    float hit_cooldown = 0.0f;
    int notoriety = 1; /* Estilo GTA: nivel de alerta del distrito (0..5) */

    Enemy enemies[4] = {
        { -4.5f, 0.7f,  2.0f, 1, 0, 60.0f, 0.0f, 0.0f },
        {  5.0f, 0.7f, -1.5f, 1, 0, 60.0f, 0.0f, 0.0f },
        {  0.0f, 0.7f, -7.5f, 1, 0, 80.0f, 0.0f, 0.0f },
        { -6.5f, 0.7f, -8.5f, 1, 0, 70.0f, 0.0f, 0.0f }
    };

    Clue clues[3] = {
        { -8.0f, 0.5f,  6.5f, "MANIFIESTO CIFRADO", "Nota del sindicato en la esquina sur.", 0 },
        {  7.5f, 0.5f,  4.0f, "LLAVE DE BRONCE",    "Abre el registro de la plaza este.", 0 },
        {  0.0f, 0.5f, -11.5f,"ARCHIVO KRONOS",     "Prueba final junto al monumento norte.", 0 }
    };

    u64 prev_tick;
    sceRtcGetCurrentTick(&prev_tick);
    u32 tick_res = sceRtcGetTickResolution();

    while (g_running) {
        u64 now_tick;
        sceRtcGetCurrentTick(&now_tick);
        float dt = (float)(now_tick - prev_tick) / (float)tick_res;
        if (dt > 0.05f) dt = 0.05f;
        if (dt < 0.001f) dt = 0.001f;
        prev_tick = now_tick;

        sceCtrlReadBufferPositive(&pad, 1);
        unsigned int pressed = pad.Buttons & ~old_pad.Buttons;
        old_pad = pad;

        if (pressed & PSP_CTRL_SELECT) {
            if (state == STATE_PLAY) state = STATE_CLUE_LOG;
            else if (state == STATE_CLUE_LOG) state = STATE_PLAY;
        }

        if (state == STATE_CUTSCENE) {
            cutscene_timer += dt;
            if ((pressed & PSP_CTRL_CROSS) || (pressed & PSP_CTRL_START) || cutscene_timer > 12.0f) {
                if (cutscene_id == 0) {
                    state = STATE_PLAY;
                } else {
                    state = STATE_VICTORY;
                }
            }
        } else if (state == STATE_PLAY) {
            /* Camara con L/R */
            if (pad.Buttons & PSP_CTRL_LTRIGGER) yaw -= 2.2f * dt;
            if (pad.Buttons & PSP_CTRL_RTRIGGER) yaw += 2.2f * dt;

            /* Analogico + D-pad */
            float ax = ((float)pad.Lx - 128.0f) / 128.0f;
            float ay = ((float)pad.Ly - 128.0f) / 128.0f;
            if (fabsf(ax) < 0.18f) ax = 0.0f;
            if (fabsf(ay) < 0.18f) ay = 0.0f;

            if (pad.Buttons & PSP_CTRL_LEFT)  ax -= 1.0f;
            if (pad.Buttons & PSP_CTRL_RIGHT) ax += 1.0f;
            if (pad.Buttons & PSP_CTRL_UP)    ay -= 1.0f;
            if (pad.Buttons & PSP_CTRL_DOWN)  ay += 1.0f;

            float speed = (dodge_timer > 0.0f) ? 13.5f : 6.2f;
            float fwd_x = sinf(yaw);
            float fwd_z = -cosf(yaw);
            float right_x = cosf(yaw);
            float right_z = sinf(yaw);

            float move_x = (fwd_x * (-ay) + right_x * ax);
            float move_z = (fwd_z * (-ay) + right_z * ax);
            float len = sqrtf(move_x * move_x + move_z * move_z);
            if (len > 1.0f) { move_x /= len; move_z /= len; }

            px = clampf(px + move_x * speed * dt, -14.5f, 14.5f);
            pz = clampf(pz + move_z * speed * dt, -14.5f, 14.5f);

            stamina = clampf(stamina + 22.0f * dt, 0.0f, 100.0f);
            if (attack_timer > 0.0f) attack_timer -= dt;
            if (parry_timer > 0.0f)  parry_timer -= dt;
            if (dodge_timer > 0.0f)  dodge_timer -= dt;
            if (hit_cooldown > 0.0f) hit_cooldown -= dt;

            /* Combate estilo God of War / Assassin's Creed */
            if ((pressed & PSP_CTRL_SQUARE) && attack_timer <= 0.0f) {
                attack_timer = 0.32f;
                for (int i = 0; i < 4; i++) {
                    if (!enemies[i].alive) continue;
                    float dx = enemies[i].x - px;
                    float dz = enemies[i].z - pz;
                    float dist = sqrtf(dx * dx + dz * dz);
                    if (dist < 3.1f) {
                        enemies[i].hp -= 35.0f;
                        enemies[i].alerted = 1;
                        enemies[i].hit_flash = 0.18f;
                        if (enemies[i].hp <= 0.0f) {
                            enemies[i].alive = 0;
                            notoriety = (notoriety < 5) ? notoriety + 1 : 5;
                        }
                    }
                }
            }
            if ((pressed & PSP_CTRL_CIRCLE) && parry_timer <= 0.0f && stamina >= 15.0f) {
                parry_timer = 0.45f;
                stamina -= 15.0f;
            }
            if ((pressed & PSP_CTRL_CROSS) && dodge_timer <= 0.0f && stamina >= 25.0f) {
                dodge_timer = 0.25f;
                stamina -= 25.0f;
            }

            /* Investigar pistas con Triangulo */
            if (pressed & PSP_CTRL_TRIANGLE) {
                for (int i = 0; i < 3; i++) {
                    if (clues[i].found) continue;
                    float dx = clues[i].x - px;
                    float dz = clues[i].z - pz;
                    if (dx * dx + dz * dz < 6.5f) {
                        clues[i].found = 1;
                    }
                }
            }

            /* IA de enemigos */
            for (int i = 0; i < 4; i++) {
                if (!enemies[i].alive) continue;
                if (enemies[i].hit_flash > 0.0f) enemies[i].hit_flash -= dt;
                if (enemies[i].attack_cd > 0.0f) enemies[i].attack_cd -= dt;

                float dx = px - enemies[i].x;
                float dz = pz - enemies[i].z;
                float dist = sqrtf(dx * dx + dz * dz);

                if (dist < 9.5f) enemies[i].alerted = 1;
                if (enemies[i].alerted && dist > 1.7f) {
                    float espeed = 2.8f + notoriety * 0.25f;
                    enemies[i].x += (dx / dist) * espeed * dt;
                    enemies[i].z += (dz / dist) * espeed * dt;
                } else if (dist <= 1.85f && enemies[i].attack_cd <= 0.0f) {
                    enemies[i].attack_cd = 1.15f;
                    if (parry_timer > 0.0f) {
                        /* Contraataque por parry */
                        enemies[i].hp -= 45.0f;
                        enemies[i].hit_flash = 0.25f;
                        if (enemies[i].hp <= 0.0f) enemies[i].alive = 0;
                    } else if (dodge_timer <= 0.0f && hit_cooldown <= 0.0f) {
                        hp -= 14.0f;
                        hit_cooldown = 0.5f;
                    }
                }
            }

            int clues_found = 0;
            for (int i = 0; i < 3; i++) if (clues[i].found) clues_found++;
            if (clues_found == 3) {
                cutscene_id = 1;
                cutscene_timer = 0.0f;
                state = STATE_CUTSCENE;
            }
            if (hp <= 0.0f) state = STATE_GAMEOVER;
        } else if (state == STATE_GAMEOVER || state == STATE_VICTORY) {
            if (pressed & PSP_CTRL_START) {
                px = 0.0f; pz = 11.0f; yaw = 0.0f;
                hp = 100.0f; stamina = 100.0f; notoriety = 1;
                for (int i = 0; i < 4; i++) { enemies[i].alive = 1; enemies[i].hp = 60.0f + (i == 2 ? 20.0f : 0.0f); enemies[i].alerted = 0; }
                for (int i = 0; i < 3; i++) clues[i].found = 0;
                cutscene_id = 0; cutscene_timer = 0.0f;
                state = STATE_CUTSCENE;
            }
        }

        /* Render */
        sceGuStart(GU_DIRECT, g_list);
        sceGuClearColor(make_abgr(18, 22, 34, 255));
        sceGuClearDepth(0);
        sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);

        if (state == STATE_CUTSCENE) {
            draw_cutscene_25d(cutscene_id, cutscene_timer);
        } else {
            sceGumMatrixMode(GU_PROJECTION);
            sceGumLoadIdentity();
            sceGumPerspective(60.0f, (float)SCR_WIDTH / (float)SCR_HEIGHT, 0.3f, 80.0f);

            sceGumMatrixMode(GU_VIEW);
            sceGumLoadIdentity();
            float cam_dist = 9.5f;
            float cam_x = px - sinf(yaw) * cam_dist;
            float cam_z = pz + cosf(yaw) * cam_dist;
            ScePspFVector3 eye = { cam_x, py + 5.2f, cam_z };
            ScePspFVector3 ctr = { px + sinf(yaw) * 2.0f, py + 0.8f, pz - cosf(yaw) * 2.0f };
            ScePspFVector3 up  = { 0.0f, 1.0f, 0.0f };
            sceGumLookAt(&eye, &ctr, &up);

            sceGumMatrixMode(GU_MODEL);
            sceGumLoadIdentity();

            /* Suelo del distrito */
            bind_texture(g_tex_street);
            draw_ground_plane(16.0f, 12.0f, make_abgr(215, 220, 235, 255));

            /* Muros perimetrales y coberturas */
            bind_texture(g_tex_wall);
            draw_box(0.0f, 2.0f, -16.0f, 33.0f, 4.0f, 1.2f, make_abgr(200, 200, 220, 255));
            draw_box(0.0f, 2.0f,  16.0f, 33.0f, 4.0f, 1.2f, make_abgr(200, 200, 220, 255));
            draw_box(-16.0f, 2.0f, 0.0f, 1.2f, 4.0f, 33.0f, make_abgr(200, 200, 220, 255));
            draw_box( 16.0f, 2.0f, 0.0f, 1.2f, 4.0f, 33.0f, make_abgr(200, 200, 220, 255));
            draw_box(-4.0f, 1.2f, -4.0f, 3.0f, 2.4f, 3.0f, make_abgr(180, 185, 205, 255));
            draw_box( 5.5f, 1.2f,  3.5f, 3.0f, 2.4f, 3.0f, make_abgr(180, 185, 205, 255));

            /* Pistas (objetos de misterio) */
            bind_texture(g_tex_prop);
            for (int i = 0; i < 3; i++) {
                if (clues[i].found) continue;
                draw_box(clues[i].x, 0.55f, clues[i].z, 1.1f, 1.1f, 1.1f, make_abgr(255, 225, 70, 255));
            }

            /* Enemigos */
            for (int i = 0; i < 4; i++) {
                if (!enemies[i].alive) continue;
                unsigned int ec = (enemies[i].hit_flash > 0.0f)
                    ? make_abgr(255, 255, 255, 255)
                    : (enemies[i].alerted ? make_abgr(235, 75, 75, 255) : make_abgr(185, 95, 115, 255));
                draw_box(enemies[i].x, 0.95f, enemies[i].z, 1.1f, 1.9f, 1.1f, ec);
            }

            /* Jugador */
            unsigned int pc = (parry_timer > 0.0f)
                ? make_abgr(90, 230, 255, 255)
                : (attack_timer > 0.0f ? make_abgr(255, 200, 70, 255) : make_abgr(120, 210, 140, 255));
            draw_box(px, 0.95f, pz, 1.0f, 1.9f, 1.0f, pc);

            /* HUD 2D */
            draw_2d_rect(14, 12, 140, 10, make_abgr(35, 35, 45, 220));
            draw_2d_rect(14, 12, 140.0f * (clampf(hp, 0, 100) / 100.0f), 10, make_abgr(220, 55, 65, 255));

            draw_2d_rect(14, 26, 110, 7, make_abgr(35, 35, 45, 220));
            draw_2d_rect(14, 26, 110.0f * (clampf(stamina, 0, 100) / 100.0f), 7, make_abgr(65, 195, 235, 255));

            if (state == STATE_CLUE_LOG) {
                draw_2d_rect(70, 52, 340, 168, make_abgr(12, 14, 22, 240));
            }
        }

        sceGuFinish();
        sceGuSync(0, 0);

        /* Texto de depuracion/HUD superpuesto */
        pspDebugScreenInit();
        pspDebugScreenSetXY(0, 0);
        if (state == STATE_CUTSCENE) {
            pspDebugScreenSetXY(18, 12);
            if (cutscene_id == 0) {
                pspDebugScreenPrintf("CINEMATICA 2.5D - SOMBRA DE KRONOS\n                  Encuentra 3 pistas y sobrevive al distrito.\n                  [X] o [START] para continuar");
            } else {
                pspDebugScreenPrintf("CINEMATICA 2.5D - CASO RESUELTO\n                  El Archivo Kronos esta en tus manos.\n                  [X] o [START] para finalizar");
            }
        } else if (state == STATE_CLUE_LOG) {
            pspDebugScreenSetXY(11, 8);
            pspDebugScreenPrintf("=== EXPEDIENTE (SELECT para cerrar) ===\n");
            for (int i = 0; i < 3; i++) {
                pspDebugScreenSetXY(11, 10 + i * 2);
                pspDebugScreenPrintf("[%c] %s: %s", clues[i].found ? 'X' : ' ', clues[i].title, clues[i].detail);
            }
        } else if (state == STATE_GAMEOVER) {
            pspDebugScreenSetXY(24, 15);
            pspDebugScreenPrintf("CAISTE EN COMBATE - [START] Reiniciar");
        } else if (state == STATE_VICTORY) {
            pspDebugScreenSetXY(24, 15);
            pspDebugScreenPrintf("MISION COMPLETADA - [START] Rejugar");
        } else {
            int found = 0;
            for (int i = 0; i < 3; i++) if (clues[i].found) found++;
            pspDebugScreenSetXY(22, 0);
            pspDebugScreenPrintf("ALERTA:%d  PISTAS:%d/3  [SQ]Golpe [O]Parry [X]Evasion [/\\]Pista", notoriety, found);
        }

        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();
    }

    sceGuTerm();
    sceKernelExitGame();
    return 0;
}
