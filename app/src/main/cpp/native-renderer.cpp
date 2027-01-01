#include "native-renderer.h"

#include <jni.h>
#include <cstddef>

namespace {

// All GPU handles. Reset in onSurfaceCreated before rebuilding.
GLuint gProgram          = 0;
GLuint gVao              = 0;
GLuint gVbo              = 0;
GLint  gPositionLocation = -1;

// IMPORTANT: #version 300 es MUST be the very first bytes of the shader.
// A leading newline (as in a raw string literal starting with \n) causes
// some Android GPU drivers to reject the shader. Use string concatenation
// so the first byte is '#'.
const char* kVertexShaderSource =
    "#version 300 es\n"
    "layout(location = 0) in vec3 aPosition;\n"
    "void main() {\n"
    "    gl_Position = vec4(aPosition, 1.0);\n"
    "}\n";

const char* kFragmentShaderSource =
    "#version 300 es\n"
    "precision mediump float;\n"
    "out vec4 fragColor;\n"
    "void main() {\n"
    "    fragColor = vec4(0.06, 0.45, 1.0, 1.0);\n"
    "}\n";

GLuint compileShader(GLenum type, const char* source) {
    GLuint shader = glCreateShader(type);
    if (shader == 0) {
        HC_LOGE("glCreateShader failed (type=%u)",
                static_cast<unsigned>(type));
        return 0;
    }

    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
        GLint logLength = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLength);
        if (logLength > 0) {
            GLchar* log = new GLchar[logLength];
            glGetShaderInfoLog(shader, logLength, nullptr, log);
            HC_LOGE("Shader compile failed (type=%u): %s",
                    static_cast<unsigned>(type), log);
            delete[] log;
        } else {
            HC_LOGE("Shader compile failed (type=%u): no log available",
                    static_cast<unsigned>(type));
        }
        glDeleteShader(shader);
        return 0;
    }

    return shader;
}

GLuint linkProgram(GLuint vertexShader, GLuint fragmentShader) {
    GLuint program = glCreateProgram();
    if (program == 0) {
        HC_LOGE("glCreateProgram failed");
        return 0;
    }

    glAttachShader(program, vertexShader);
    glAttachShader(program, fragmentShader);
    glLinkProgram(program);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        GLint logLength = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLength);
        if (logLength > 0) {
            GLchar* log = new GLchar[logLength];
            glGetProgramInfoLog(program, logLength, nullptr, log);
            HC_LOGE("Program link failed: %s", log);
            delete[] log;
        } else {
            HC_LOGE("Program link failed: no log available");
        }
        glDeleteProgram(program);
        return 0;
    }

    return program;
}

void logGlError(const char* where) {
    GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        HC_LOGE("GL error at %s: 0x%04x", where, static_cast<unsigned>(err));
    }
}

bool buildRenderResources() {
    GLuint vertexShader = compileShader(GL_VERTEX_SHADER, kVertexShaderSource);
    if (vertexShader == 0) return false;

    GLuint fragmentShader = compileShader(GL_FRAGMENT_SHADER, kFragmentShaderSource);
    if (fragmentShader == 0) {
        glDeleteShader(vertexShader);
        return false;
    }

    GLuint program = linkProgram(vertexShader, fragmentShader);

    // Shader objects are no longer needed once linked.
    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);

    if (program == 0) return false;

    gProgram = program;

    gPositionLocation = glGetAttribLocation(gProgram, "aPosition");
    if (gPositionLocation < 0) {
        HC_LOGE("Attribute 'aPosition' not found; falling back to location 0");
        gPositionLocation = 0;
    }

    const GLfloat vertices[] = {
         0.0f,  0.6f, 0.0f,
        -0.6f, -0.4f, 0.0f,
         0.6f, -0.4f, 0.0f
    };

    glGenVertexArrays(1, &gVao);
    glBindVertexArray(gVao);

    glGenBuffers(1, &gVbo);
    glBindBuffer(GL_ARRAY_BUFFER, gVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);

    glEnableVertexAttribArray(static_cast<GLuint>(gPositionLocation));
    glVertexAttribPointer(
        static_cast<GLuint>(gPositionLocation),
        3,
        GL_FLOAT,
        GL_FALSE,
        static_cast<GLsizei>(3 * sizeof(GLfloat)),
        nullptr
    );

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    logGlError("buildRenderResources");

    return true;
}

}  // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_heartcity_unlimitedlife_NativeBridge_onSurfaceCreated(
    JNIEnv* /*env*/,
    jobject /*thiz*/
) {
    // New or recreated EGL context. Any stored handles belong to a context
    // that no longer exists; their GPU resources were released by the driver.
    // Reset to 0 and rebuild.
    gProgram          = 0;
    gVao              = 0;
    gVbo              = 0;
    gPositionLocation = -1;

    // Slightly brighter than pure black so we can see the GL surface is alive.
    glClearColor(0.05f, 0.05f, 0.10f, 1.0f);

    if (buildRenderResources()) {
        const char* glVersion =
            reinterpret_cast<const char*>(glGetString(GL_VERSION));
        HC_LOGI("Native renderer initialised (GLES %s)",
                glVersion ? glVersion : "unknown");
    } else {
        HC_LOGE("Native renderer failed to initialise; nothing will be drawn");
    }
}

JNIEXPORT void JNICALL
Java_com_heartcity_unlimitedlife_NativeBridge_onSurfaceChanged(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jint width,
    jint height
) {
    if (width <= 0 || height <= 0) return;
    glViewport(0, 0, width, height);
}

JNIEXPORT void JNICALL
Java_com_heartcity_unlimitedlife_NativeBridge_onDrawFrame(
    JNIEnv* /*env*/,
    jobject /*thiz*/
) {
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    if (gProgram == 0 || gVao == 0) {
        return;
    }

    glUseProgram(gProgram);
    glBindVertexArray(gVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glUseProgram(0);

    logGlError("onDrawFrame");
}

}  // extern "C"
