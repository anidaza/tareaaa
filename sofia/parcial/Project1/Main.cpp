#include <iostream>
#include <vector>
#include <cmath>

#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

// ──────────────────────────────────────────
//  Constantes globales
// ──────────────────────────────────────────
static const int   HEART_SEGMENTS = 64;       // resolución del corazón
static const float CAM_SPEED = 0.05f;
static const float MOUSE_SENSITIVITY = 0.1f;

// ──────────────────────────────────────────
//  Estado de cámara (encapsulado en struct)
// ──────────────────────────────────────────
struct Camera {
    glm::vec3 position{ 0.0f, 0.0f, 8.0f };
    glm::vec3 front{ 0.0f, 0.0f,-1.0f };
    glm::vec3 up{ 0.0f, 1.0f, 0.0f };
    float     yaw = -90.0f;
    float     pitch = 0.0f;
    float     lastX = 400.0f;
    float     lastY = 300.0f;
    bool      firstMove = true;
};

static Camera gCam;

// ──────────────────────────────────────────
//  Callbacks GLFW
// ──────────────────────────────────────────
void onResize(GLFWwindow*, int w, int h) {
    glViewport(0, 0, w, h);
}

void onMouse(GLFWwindow*, double xpos, double ypos) {
    if (gCam.firstMove) {
        gCam.lastX = (float)xpos;
        gCam.lastY = (float)ypos;
        gCam.firstMove = false;
    }

    float dx = ((float)xpos - gCam.lastX) * MOUSE_SENSITIVITY;
    float dy = (gCam.lastY - (float)ypos) * MOUSE_SENSITIVITY;
    gCam.lastX = (float)xpos;
    gCam.lastY = (float)ypos;

    gCam.yaw += dx;
    gCam.pitch = glm::clamp(gCam.pitch + dy, -89.0f, 89.0f);

    gCam.front = glm::normalize(glm::vec3{
        cos(glm::radians(gCam.yaw)) * cos(glm::radians(gCam.pitch)),
        sin(glm::radians(gCam.pitch)),
        sin(glm::radians(gCam.yaw)) * cos(glm::radians(gCam.pitch))
        });
}

// ──────────────────────────────────────────
//  Shaders
// ──────────────────────────────────────────
static const char* VS = R"glsl(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUV;

out vec2 vUV;
uniform mat4 uMVP;

void main() {
    gl_Position = uMVP * vec4(aPos, 1.0);
    vUV = aUV;
}
)glsl";

// ── Shaders para la línea Bézier (color plano, sin textura) ──
static const char* VS_LINE = R"glsl(
#version 330 core
layout(location = 0) in vec3 aPos;
uniform mat4 uVP;          // solo View-Projection (la curva está en espacio mundo)

void main() {
    gl_Position = uVP * vec4(aPos, 1.0);
}
)glsl";

static const char* FS_LINE = R"glsl(
#version 330 core
out vec4 FragColor;
uniform vec4 uColor;       // color de la línea, pasado desde CPU

void main() {
    FragColor = uColor;
}
)glsl";

// Color rosa/rojo intenso mezclado con la textura
static const char* FS = R"glsl(
#version 330 core
in  vec2 vUV;
out vec4 FragColor;

uniform sampler2D uTex;

void main() {
    vec4 texel  = texture(uTex, vUV);
    // Tono rojo-magenta vibrante
    vec4 tint   = vec4(0.95, 0.08, 0.35, 1.0);
    // Mezcla: 45% textura, 55% tinte
    FragColor   = mix(texel, tint, 0.55);
}
)glsl";

// ──────────────────────────────────────────
//  Compilar y enlazar shaders
// ──────────────────────────────────────────
GLuint compileShader(GLenum type, const char* src) {
    GLuint id = glCreateShader(type);
    glShaderSource(id, 1, &src, nullptr);
    glCompileShader(id);
    GLint ok; glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512]; glGetShaderInfoLog(id, 512, nullptr, log);
        std::cerr << "Shader error:\n" << log << '\n';
    }
    return id;
}

GLuint linkProgram(const char* vsSrc, const char* fsSrc) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

GLuint buildShaderProgram() { return linkProgram(VS, FS); }
GLuint buildLineShaderProgram() { return linkProgram(VS_LINE, FS_LINE); }

// ──────────────────────────────────────────
//  Geometría: corazón 3D (extruido)
//  Ecuación paramétrica clásica del corazón
// ──────────────────────────────────────────
struct Vertex { float pos[3]; float uv[2]; };

void buildHeart(std::vector<Vertex>& verts, std::vector<GLuint>& idx) {
    // Genera el perfil 2D del corazón en ambas caras (front / back)
    // y conecta los bordes laterales.

    const int N = HEART_SEGMENTS;
    const float depth = 0.3f; // grosor del corazón

    auto heartPoint = [](float t) -> glm::vec2 {
        // Fórmula paramétrica (t: 0..2π)
        float x = 16.0f * powf(sinf(t), 3.0f);
        float y = 13.0f * cosf(t)
            - 5.0f * cosf(2.0f * t)
            - 2.0f * cosf(3.0f * t)
            - cosf(4.0f * t);
        // Normalizar a rango [-1,1]
        return glm::vec2(x / 16.0f, y / 13.0f);
        };

    // Índice base para cara frontal y trasera
    int frontBase = 0;
    int backBase = N;

    // --- Vértices cara frontal y trasera ---
    for (int i = 0; i < N; ++i) {
        float t = (float)i / N * glm::two_pi<float>();
        glm::vec2 p = heartPoint(t);

        // UV: mapear corazón a [0,1]
        float u = (p.x + 1.0f) * 0.5f;
        float v = (p.y + 1.0f) * 0.5f;

        // Frontal (z = +depth/2)
        verts.push_back({ { p.x, p.y,  depth * 0.5f }, { u, v } });
        // Trasero (z = -depth/2)
        verts.push_back({ { p.x, p.y, -depth * 0.5f }, { u, v } });
    }

    // Centro frontal y trasero (para fan triangles)
    int centerFront = (int)verts.size();
    verts.push_back({ { 0.0f, 0.0f,  depth * 0.5f }, { 0.5f, 0.5f } });
    int centerBack = (int)verts.size();
    verts.push_back({ { 0.0f, 0.0f, -depth * 0.5f }, { 0.5f, 0.5f } });

    // --- Triangles: cara frontal (fan) ---
    for (int i = 0; i < N; ++i) {
        int a = i * 2;           // vértice frontal actual
        int b = ((i + 1) % N) * 2; // siguiente frontal
        idx.push_back(centerFront);
        idx.push_back(a);
        idx.push_back(b);
    }

    // --- Triangles: cara trasera (fan, winding invertido) ---
    for (int i = 0; i < N; ++i) {
        int a = i * 2 + 1;
        int b = ((i + 1) % N) * 2 + 1;
        idx.push_back(centerBack);
        idx.push_back(b);
        idx.push_back(a);
    }

    // --- Triangles: banda lateral (borde) ---
    for (int i = 0; i < N; ++i) {
        int f0 = i * 2;
        int f1 = ((i + 1) % N) * 2;
        int b0 = f0 + 1;
        int b1 = f1 + 1;

        idx.push_back(f0); idx.push_back(b0); idx.push_back(f1);
        idx.push_back(f1); idx.push_back(b0); idx.push_back(b1);
    }
}

// ──────────────────────────────────────────
//  Curva Bézier cúbica
// ──────────────────────────────────────────
glm::vec3 cubicBezier(glm::vec3 A, glm::vec3 B, glm::vec3 C, glm::vec3 D, float t) {
    float u = 1.0f - t;
    return u * u * u * A + 3.0f * u * u * t * B + 3.0f * u * t * t * C + t * t * t * D;
}

// ──────────────────────────────────────────
//  Entrada de teclado
// ──────────────────────────────────────────
bool handleInput(GLFWwindow* win, bool& animating, bool& spaceWasDown) {
    if (glfwGetKey(win, GLFW_KEY_ESCAPE) == GLFW_PRESS) return false;

    glm::vec3 right = glm::normalize(glm::cross(gCam.front, gCam.up));

    if (glfwGetKey(win, GLFW_KEY_W) == GLFW_PRESS) gCam.position += CAM_SPEED * gCam.front;
    if (glfwGetKey(win, GLFW_KEY_S) == GLFW_PRESS) gCam.position -= CAM_SPEED * gCam.front;
    if (glfwGetKey(win, GLFW_KEY_A) == GLFW_PRESS) gCam.position -= CAM_SPEED * right;
    if (glfwGetKey(win, GLFW_KEY_D) == GLFW_PRESS) gCam.position += CAM_SPEED * right;

    bool spaceNow = (glfwGetKey(win, GLFW_KEY_SPACE) == GLFW_PRESS);
    if (spaceNow && !spaceWasDown) animating = !animating;
    spaceWasDown = spaceNow;

    return true;
}

// ──────────────────────────────────────────
//  MAIN
// ──────────────────────────────────────────
int main() {
    // ── Init GLFW ──
    glfwInit();
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    const GLFWvidmode* mode = glfwGetVideoMode(monitor);

    GLFWwindow* window = glfwCreateWindow(
        mode->width, mode->height, "Corazon OpenGL", monitor, nullptr);
    if (!window) {
        std::cerr << "Error: no se pudo crear la ventana\n";
        glfwTerminate();
        return -1;
    }

    glfwMakeContextCurrent(window);
    glfwSetFramebufferSizeCallback(window, onResize);
    glfwSetCursorPosCallback(window, onMouse);
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    gladLoadGL();
    glEnable(GL_DEPTH_TEST);

    // ── Geometría del corazón ──
    std::vector<Vertex>  verts;
    std::vector<GLuint>  indices;
    buildHeart(verts, indices);

    GLuint VAO, VBO, EBO;
    glGenVertexArrays(1, &VAO);
    glGenBuffers(1, &VBO);
    glGenBuffers(1, &EBO);

    glBindVertexArray(VAO);

    glBindBuffer(GL_ARRAY_BUFFER, VBO);
    glBufferData(GL_ARRAY_BUFFER,
        verts.size() * sizeof(Vertex), verts.data(), GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,
        indices.size() * sizeof(GLuint), indices.data(), GL_STATIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
        sizeof(Vertex), (void*)offsetof(Vertex, pos));
    glEnableVertexAttribArray(0);

    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE,
        sizeof(Vertex), (void*)offsetof(Vertex, uv));
    glEnableVertexAttribArray(1);

    glBindVertexArray(0);

    // ── Curva Bézier visible: generar puntos y subir a GPU ──
    // Los mismos puntos de control que se usan para mover el corazón
    glm::vec3 bezP0(-4.0f, 0.0f, -4.0f);
    glm::vec3 bezP1(0.0f, 5.0f, 4.0f);
    glm::vec3 bezP2(4.0f, -5.0f, 4.0f);
    glm::vec3 bezP3(-4.0f, 0.0f, -4.0f);

    const int CURVE_STEPS = 200;
    std::vector<float> curveVerts;
    curveVerts.reserve(CURVE_STEPS * 3);
    for (int i = 0; i <= CURVE_STEPS; ++i) {
        float t = (float)i / CURVE_STEPS;
        glm::vec3 p = cubicBezier(bezP0, bezP1, bezP2, bezP3, t);
        curveVerts.push_back(p.x);
        curveVerts.push_back(p.y);
        curveVerts.push_back(p.z);
    }

    GLuint curveVAO, curveVBO;
    glGenVertexArrays(1, &curveVAO);
    glGenBuffers(1, &curveVBO);

    glBindVertexArray(curveVAO);
    glBindBuffer(GL_ARRAY_BUFFER, curveVBO);
    glBufferData(GL_ARRAY_BUFFER,
        curveVerts.size() * sizeof(float), curveVerts.data(), GL_STATIC_DRAW);
    // Solo posición (location 0), 3 floats, sin UV
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glBindVertexArray(0);

    // ── Textura ──
    GLuint texture;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    {
        int w, h, ch;
        unsigned char* px = stbi_load(
            "C:\\Users\\PERSONAL\\Documents\\stb-master\\data\\textura.jpg",
            &w, &h, &ch, 0);
        if (px) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0,
                GL_RGB, GL_UNSIGNED_BYTE, px);
            glGenerateMipmap(GL_TEXTURE_2D);
            stbi_image_free(px);
        }
        else {
            std::cerr << "Advertencia: textura no cargada, usando color solido\n";
            // Textura de 1×1 blanca como fallback
            unsigned char white[] = { 255, 255, 255 };
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1, 1, 0,
                GL_RGB, GL_UNSIGNED_BYTE, white);
        }
    }

    // ── Shaders ──
    GLuint prog = buildShaderProgram();
    GLuint lineProg = buildLineShaderProgram();
    GLint  mvpLoc = glGetUniformLocation(prog, "uMVP");
    GLint  vpLoc = glGetUniformLocation(lineProg, "uVP");
    GLint  colLoc = glGetUniformLocation(lineProg, "uColor");

    // Puntos de control ya declarados arriba con la curva visible
    float tBez = 0.0f;
    bool  animating = false;
    bool  spaceWasDown = false;

    // ── Loop principal ──
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        if (!handleInput(window, animating, spaceWasDown))
            break;

        if (animating) {
            tBez += 0.0003f;            // velocidad de recorrido
            if (tBez > 1.0f) tBez = 0.0f;
        }

        glClearColor(0.05f, 0.02f, 0.08f, 1.0f); // fondo morado muy oscuro
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glUseProgram(prog);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture);
        glUniform1i(glGetUniformLocation(prog, "uTex"), 0);

        // Matrices
        int fbW, fbH;
        glfwGetFramebufferSize(window, &fbW, &fbH);
        float aspect = (float)fbW / (float)fbH;

        glm::mat4 proj = glm::perspective(glm::radians(55.0f), aspect, 0.1f, 100.0f);
        glm::mat4 view = glm::lookAt(gCam.position,
            gCam.position + gCam.front,
            gCam.up);

        glm::vec3 pos = cubicBezier(bezP0, bezP1, bezP2, bezP3, tBez);

        // Rotación continua alrededor del eje Y para que se vea el corazón 3D
        float elapsed = (float)glfwGetTime();
        glm::mat4 model = glm::translate(glm::mat4(1.0f), pos);
        model = glm::rotate(model, elapsed * 1.2f, glm::vec3(0.0f, 1.0f, 0.0f));
        model = glm::scale(model, glm::vec3(0.9f));     // tamaño final

        glm::mat4 mvp = proj * view * model;
        glUniformMatrix4fv(mvpLoc, 1, GL_FALSE, glm::value_ptr(mvp));

        glBindVertexArray(VAO);
        glDrawElements(GL_TRIANGLES, (GLsizei)indices.size(), GL_UNSIGNED_INT, nullptr);

        // ── Dibujar la curva Bézier visible ──
        // Usamos el shader de color plano y VP sin modelo (la curva está en mundo)
        glUseProgram(lineProg);
        glm::mat4 vp = proj * view;
        glUniformMatrix4fv(vpLoc, 1, GL_FALSE, glm::value_ptr(vp));
        // Color cian brillante para contrastar con el corazón rojo
        glUniform4f(colLoc, 0.0f, 0.95f, 0.85f, 1.0f);

        glLineWidth(2.5f);   // grosor de la línea (nota: valores >1 pueden ignorarse en algunas GPUs)
        glBindVertexArray(curveVAO);
        glDrawArrays(GL_LINE_STRIP, 0, CURVE_STEPS + 1);
        glBindVertexArray(0);

        glfwSwapBuffers(window);
    }

    // ── Limpieza ──
    glDeleteVertexArrays(1, &VAO);
    glDeleteBuffers(1, &VBO);
    glDeleteBuffers(1, &EBO);
    glDeleteVertexArrays(1, &curveVAO);
    glDeleteBuffers(1, &curveVBO);
    glDeleteTextures(1, &texture);
    glDeleteProgram(prog);
    glDeleteProgram(lineProg);

    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}