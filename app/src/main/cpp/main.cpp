#include <android_native_app_glue.h>
#include <android/log.h>
#include <android/input.h>
#include <android/native_window.h>
#include <android/looper.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#include <algorithm>
#include <vector>
#include <cstdint>
#include <time.h>

#define LOG_TAG "WildlandDrives"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

struct Game {
    float speed = 0.0f;
    float carX = 0.0f;
    float roadMovement = 0.0f;

    bool left = false;
    bool right = false;
    bool accelerate = false;
    bool brake = false;
};

struct App {
    android_app* android = nullptr;

    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;

    GLuint program = 0;
    GLuint vao = 0;
    GLuint vbo = 0;

    GLint colorUniform = -1;

    int width = 0;
    int height = 0;

    bool ready = false;

    double lastTime = 0.0;

    Game game;
};

static double getTime() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);

    return static_cast<double>(t.tv_sec) +
           static_cast<double>(t.tv_nsec) / 1e9;
}

static GLuint makeShader(GLenum type, const char* source) {
    GLuint shader = glCreateShader(type);

    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint success = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);

    if (!success) {
        char error[1024]{};

        glGetShaderInfoLog(
            shader, sizeof(error), nullptr, error
        );

        LOGE("Shader error: %s", error);

        glDeleteShader(shader);
        return 0;
    }

    return shader;
}

static bool makeProgram(App& app) {
    const char* vertex = R"(
        #version 300 es

        layout(location = 0) in vec2 position;

        void main() {
            gl_Position = vec4(position, 0.0, 1.0);
        }
    )";

    const char* fragment = R"(
        #version 300 es

        precision mediump float;

        uniform vec4 color;
        out vec4 outputColor;

        void main() {
            outputColor = color;
        }
    )";

    GLuint vs = makeShader(GL_VERTEX_SHADER, vertex);
    if (!vs) return false;

    GLuint fs = makeShader(GL_FRAGMENT_SHADER, fragment);
    if (!fs) {
        glDeleteShader(vs);
        return false;
    }

    app.program = glCreateProgram();

    glAttachShader(app.program, vs);
    glAttachShader(app.program, fs);

    glLinkProgram(app.program);

    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint success = GL_FALSE;
    glGetProgramiv(app.program, GL_LINK_STATUS, &success);

    if (!success) {
        char error[1024]{};

        glGetProgramInfoLog(
            app.program, sizeof(error), nullptr, error
        );

        LOGE("Program link error: %s", error);

        glDeleteProgram(app.program);
        app.program = 0;

        return false;
    }

    app.colorUniform =
        glGetUniformLocation(app.program, "color");

    return app.colorUniform >= 0;
}

static void cleanup(App& app) {
    if (app.display == EGL_NO_DISPLAY) {
        app.ready = false;
        return;
    }

    if (app.context != EGL_NO_CONTEXT) {
        eglMakeCurrent(
            app.display,
            EGL_NO_SURFACE,
            EGL_NO_SURFACE,
            EGL_NO_CONTEXT
        );

        if (app.vbo) glDeleteBuffers(1, &app.vbo);
        if (app.vao) glDeleteVertexArrays(1, &app.vao);
        if (app.program) glDeleteProgram(app.program);

        eglDestroyContext(app.display, app.context);
        app.context = EGL_NO_CONTEXT;
    }

    if (app.surface != EGL_NO_SURFACE) {
        eglDestroySurface(app.display, app.surface);
        app.surface = EGL_NO_SURFACE;
    }

    eglTerminate(app.display);
    app.display = EGL_NO_DISPLAY;

    app.ready = false;
}

static bool initialize(App& app) {
    app.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);

    if (app.display == EGL_NO_DISPLAY) {
        LOGE("Cannot get EGL display");
        return false;
    }

    if (eglInitialize(app.display, nullptr, nullptr) != EGL_TRUE) {
        LOGE("Cannot initialize EGL");
        cleanup(app);
        return false;
    }

    const EGLint attributes[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 16,
        EGL_NONE
    };

    EGLConfig config{};
    EGLint count = 0;

    if (eglChooseConfig(
            app.display,
            attributes,
            &config,
            1,
            &count
        ) != EGL_TRUE || count == 0) {

        LOGE("No EGL configuration found");
        cleanup(app);
        return false;
    }

    EGLint format = 0;

    eglGetConfigAttrib(
        app.display,
        config,
        EGL_NATIVE_VISUAL_ID,
        &format
    );

    ANativeWindow_setBuffersGeometry(
        app.android->window,
        0,
        0,
        format
    );

    const EGLint contextAttributes[] = {
        EGL_CONTEXT_CLIENT_VERSION, 3,
        EGL_NONE
    };

    app.context = eglCreateContext(
        app.display,
        config,
        EGL_NO_CONTEXT,
        contextAttributes
    );

    if (app.context == EGL_NO_CONTEXT) {
        LOGE("Cannot create GLES context");
        cleanup(app);
        return false;
    }

    app.surface = eglCreateWindowSurface(
        app.display,
        config,
        app.android->window,
        nullptr
    );

    if (app.surface == EGL_NO_SURFACE) {
        LOGE("Cannot create window surface");
        cleanup(app);
        return false;
    }

    if (eglMakeCurrent(
            app.display,
            app.surface,
            app.surface,
            app.context
        ) != EGL_TRUE) {

        LOGE("Cannot make EGL context current");
        cleanup(app);
        return false;
    }

    eglQuerySurface(
        app.display, app.surface,
        EGL_WIDTH, &app.width
    );

    eglQuerySurface(
        app.display, app.surface,
        EGL_HEIGHT, &app.height
    );

    glViewport(0, 0, app.width, app.height);

    if (!makeProgram(app)) {
        cleanup(app);
        return false;
    }

    glGenVertexArrays(1, &app.vao);
    glGenBuffers(1, &app.vbo);

    glBindVertexArray(app.vao);
    glBindBuffer(GL_ARRAY_BUFFER, app.vbo);

    glEnableVertexAttribArray(0);

    glVertexAttribPointer(
        0, 2, GL_FLOAT, GL_FALSE,
        2 * sizeof(float), nullptr
    );

    glDisable(GL_DEPTH_TEST);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    app.ready = true;
    app.lastTime = getTime();

    return true;
}

static void addQuad(
    std::vector<float>& v,
    float l, float b,
    float r, float t
) {
    v.insert(v.end(), {
        l, b, r, b, r, t,
        l, b, r, t, l, t
    });
}

static void addTriangle(
    std::vector<float>& v,
    float x1, float y1,
    float x2, float y2,
    float x3, float y3
) {
    v.insert(v.end(), {
        x1, y1, x2, y2, x3, y3
    });
}

static void draw(
    App& app,
    const std::vector<float>& vertices,
    float r, float g, float b,
    float a = 1.0f
) {
    if (vertices.empty()) return;

    glUseProgram(app.program);
    glBindVertexArray(app.vao);
    glBindBuffer(GL_ARRAY_BUFFER, app.vbo);

    glBufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(
            vertices.size() * sizeof(float)
        ),
        vertices.data(),
        GL_STREAM_DRAW
    );

    glUniform4f(app.colorUniform, r, g, b, a);

    glDrawArrays(
        GL_TRIANGLES,
        0,
        static_cast<GLsizei>(vertices.size() / 2)
    );
}

static void rectangle(
    App& app,
    float l, float b,
    float r, float t,
    float red, float green, float blue,
    float alpha = 1.0f
) {
    std::vector<float> v;
    addQuad(v, l, b, r, t);
    draw(app, v, red, green, blue, alpha);
}

static void drawMountains(App& app) {
    std::vector<float> v;

    addTriangle(v, -1.0f, -0.12f, -0.72f, 0.60f, -0.35f, -0.12f);
    addTriangle(v, -0.65f, -0.12f, -0.12f, 0.76f, 0.42f, -0.12f);
    addTriangle(v, 0.12f, -0.12f, 0.65f, 0.62f, 1.0f, -0.12f);

    draw(app, v, 0.30f, 0.43f, 0.47f);

    std::vector<float> near;

    addTriangle(near, -1.0f, -0.20f, -0.70f, 0.25f, -0.30f, -0.20f);
    addTriangle(near, -0.40f, -0.20f, 0.18f, 0.40f, 0.70f, -0.20f);
    addTriangle(near, 0.50f, -0.20f, 0.80f, 0.28f, 1.0f, -0.20f);

    draw(app, near, 0.13f, 0.30f, 0.18f);
}

static void drawTrees(App& app) {
    std::vector<float> trunks;
    std::vector<float> leaves;

    const float positions[] = {
        -0.94f, -0.76f, -0.57f,
         0.57f,  0.76f,  0.94f
    };

    for (float x : positions) {
        addQuad(trunks, x - 0.018f, -0.55f, x + 0.018f, -0.18f);
        addTriangle(leaves, x - 0.12f, -0.22f, x + 0.12f, -0.22f, x, 0.12f);
    }

    draw(app, trunks, 0.28f, 0.16f, 0.07f);
    draw(app, leaves, 0.04f, 0.22f, 0.10f);
}

static void drawRoad(App& app) {
    std::vector<float> road;

    addTriangle(road, -0.22f, -0.12f, 0.22f, -0.12f, 0.85f, -1.0f);
    addTriangle(road, -0.22f, -0.12f, 0.85f, -1.0f, -0.85f, -1.0f);

    draw(app, road, 0.18f, 0.19f, 0.20f);

    std::vector<float> lines;

    for (int i = 0; i < 5; ++i) {
        float y = 0.20f -
            std::fmod(app.game.roadMovement + i * 0.30f, 1.30f);

        if (y < -0.90f) continue;

        float w = 0.008f + (0.20f - y) * 0.012f;

        addQuad(lines, -w, y - 0.08f, w, y);
    }

    draw(app, lines, 0.96f, 0.89f, 0.65f);
}

static void drawCar(App& app) {
    float x = app.game.carX;

    std::vector<float> wheels;
    addQuad(wheels, x - 0.14f, -0.92f, x - 0.08f, -0.72f);
    addQuad(wheels, x + 0.08f, -0.92f, x + 0.14f, -0.72f);

    draw(app, wheels, 0.025f, 0.025f, 0.025f);

    std::vector<float> body;
    addQuad(body, x - 0.115f, -0.92f, x + 0.115f, -0.70f);
    addTriangle(body, x - 0.115f, -0.70f, x + 0.115f, -0.70f, x, -0.59f);

    draw(app, body, 0.96f, 0.24f, 0.05f);

    rectangle(
        app,
        x - 0.065f, -0.76f,
        x + 0.065f, -0.68f,
        0.10f, 0.23f, 0.34f
    );

    rectangle(
        app,
        x - 0.09f, -0.90f,
        x - 0.045f, -0.87f,
        1.0f, 0.90f, 0.55f
    );

    rectangle(
        app,
        x + 0.045f, -0.90f,
        x + 0.09f, -0.87f,
        1.0f, 0.90f, 0.55f
    );
}

static void drawHUD(App& app) {
    rectangle(
        app, -0.96f, 0.70f, -0.72f, 0.94f,
        0.02f, 0.03f, 0.04f, 0.70f
    );

    rectangle(
        app, -0.92f, 0.76f, -0.76f, 0.80f,
        0.92f, 0.92f, 0.85f
    );

    rectangle(
        app, -0.92f, 0.82f, -0.76f, 0.86f,
        0.92f, 0.92f, 0.85f
    );
}

static void drawControls(App& app) {
    rectangle(app, -0.96f, -0.94f, -0.67f, -0.62f,
              0.03f, 0.04f, 0.05f, 0.60f);

    rectangle(app, -0.62f, -0.94f, -0.33f, -0.62f,
              0.03f, 0.04f, 0.05f, 0.60f);

    rectangle(app, 0.65f, -0.94f, 0.96f, -0.60f,
              0.05f, 0.32f, 0.12f, 0.65f);

    rectangle(app, 0.65f, 0.60f, 0.96f, 0.94f,
              0.45f, 0.06f, 0.05f, 0.65f);
}

static void render(App& app) {
    glViewport(0, 0, app.width, app.height);

    glClearColor(0.48f, 0.72f, 0.88f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    rectangle(
        app, -1.0f, -1.0f, 1.0f, -0.12f,
        0.12f, 0.29f, 0.14f
    );

    drawMountains(app);
    drawTrees(app);
    drawRoad(app);
    drawCar(app);
    drawHUD(app);
    drawControls(app);
}

static void update(App& app, float dt) {
    Game& g = app.game;

    dt = std::clamp(dt, 0.0f, 0.05f);

    if (g.accelerate) g.speed += 55.0f * dt;
    if (g.brake) g.speed -= 100.0f * dt;

    if (!g.accelerate && !g.brake) {
        g.speed -= 10.0f * dt;
    }

    g.speed = std::clamp(g.speed, 0.0f, 180.0f);

    float steering = 0.0f;

    if (g.left) steering -= 1.0f;
    if (g.right) steering += 1.0f;

    g.carX += steering * (0.55f + g.speed / 180.0f * 0.35f) * dt;
    g.carX = std::clamp(g.carX, -0.60f, 0.60f);

    g.roadMovement += g.speed * dt * 0.004f;

    if (g.roadMovement > 1.30f) {
        g.roadMovement -= 1.30f;
    }
}

static void resetControls(Game& g) {
    g.left = false;
    g.right = false;
    g.accelerate = false;
    g.brake = false;
}

static int32_t inputHandler(
    android_app* android,
    AInputEvent* event
) {
    if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION) {
        return 0;
    }

    App* app = static_cast<App*>(android->userData);

    if (!app || !app->ready) return 0;

    int action = AMotionEvent_getAction(event);
    int masked = action & AMOTION_EVENT_ACTION_MASK;

    if (masked == AMOTION_EVENT_ACTION_UP ||
        masked == AMOTION_EVENT_ACTION_CANCEL) {

        resetControls(app->game);
        return 1;
    }

    int released = -1;

    if (masked == AMOTION_EVENT_ACTION_POINTER_UP) {
        released = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK)
                   >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
    }

    resetControls(app->game);

    int count = AMotionEvent_getPointerCount(event);

    for (int i = 0; i < count; ++i) {
        if (i == released) continue;

        float x = AMotionEvent_getX(event, i) / app->width;
        float y = AMotionEvent_getY(event, i) / app->height;

        if (x < 0.42f && y > 0.55f) {
            if (x < 0.21f) app->game.left = true;
            else app->game.right = true;
        }

        if (x > 0.58f) {
            if (y > 0.55f) app->game.accelerate = true;
            else app->game.brake = true;
        }
    }

    return 1;
}

static void commandHandler(android_app* android, int32_t command) {
    App* app = static_cast<App*>(android->userData);

    if (!app) return;

    switch (command) {
        case APP_CMD_INIT_WINDOW:
            if (android->window) {
                if (!initialize(*app)) {
                    LOGE("Graphics initialization failed");
                }
            }
            break;

        case APP_CMD_TERM_WINDOW:
            cleanup(*app);
            resetControls(app->game);
            break;

        case APP_CMD_LOST_FOCUS:
            resetControls(app->game);
            break;

        case APP_CMD_WINDOW_RESIZED:
            if (app->ready) {
                eglQuerySurface(
                    app->display, app->surface,
                    EGL_WIDTH, &app->width
                );

                eglQuerySurface(
                    app->display, app->surface,
                    EGL_HEIGHT, &app->height
                );

                glViewport(0, 0, app->width, app->height);
            }
            break;

        default:
            break;
    }
}

void android_main(android_app* android) {
    app_dummy();

    App app{};
    app.android = android;

    android->userData = &app;
    android->onAppCmd = commandHandler;
    android->onInputEvent = inputHandler;

    while (!android->destroyRequested) {
        int events = 0;
        android_poll_source* source = nullptr;

        int timeout = app.ready ? 0 : -1;

        int result = ALooper_pollOnce(
            timeout,
            nullptr,
            &events,
            reinterpret_cast<void**>(&source)
        );

        if (result >= 0 && source) {
            source->process(android, source);
        }

        if (android->destroyRequested) break;

        if (!app.ready) continue;

        while (ALooper_pollOnce(
            0, nullptr, &events,
            reinterpret_cast<void**>(&source)
        ) >= 0) {
            if (source) source->process(android, source);
            if (android->destroyRequested) break;
        }

        if (android->destroyRequested || !app.ready) continue;

        double now = getTime();

        float dt = static_cast<float>(now - app.lastTime);
        app.lastTime = now;

        update(app, dt);
        render(app);

        if (eglSwapBuffers(app.display, app.surface) != EGL_TRUE) {
            LOGE("Frame swap failed: %d", eglGetError());
        }
    }

    cleanup(app);
}