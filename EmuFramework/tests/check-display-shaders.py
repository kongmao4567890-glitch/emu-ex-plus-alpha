#!/usr/bin/env python3
"""Compile/link and render the display filters with Mesa EGL (no Python packages).

Run on Linux with libEGL.so.1 and libGL.so.1 installed. Exercises Imagine's
GLSL 100, 300 es and 330 compatibility prefixes on a surfaceless context.
"""
import ctypes as C
from pathlib import Path

EGL = C.CDLL('libEGL.so.1')
GL = C.CDLL('libGL.so.1')
I, U, F, P = C.c_int, C.c_uint, C.c_float, C.c_void_p


def bind(lib, name, result, *args):
    fn = getattr(lib, name)
    fn.restype, fn.argtypes = result, args
    return fn


platform = bind(EGL, 'eglGetPlatformDisplay', P, U, P, C.POINTER(I))
initialize = bind(EGL, 'eglInitialize', U, P, P, P)
choose = bind(EGL, 'eglChooseConfig', U, P, C.POINTER(I), C.POINTER(P), I, C.POINTER(I))
api = bind(EGL, 'eglBindAPI', U, U)
context = bind(EGL, 'eglCreateContext', P, P, P, P, C.POINTER(I))
surface = bind(EGL, 'eglCreatePbufferSurface', P, P, P, C.POINTER(I))
current = bind(EGL, 'eglMakeCurrent', U, P, P, P, P)
destroy_context = bind(EGL, 'eglDestroyContext', U, P, P)
destroy_surface = bind(EGL, 'eglDestroySurface', U, P, P)
terminate = bind(EGL, 'eglTerminate', U, P)
create_shader = bind(GL, 'glCreateShader', U, U)
source = bind(GL, 'glShaderSource', None, U, I, C.POINTER(C.c_char_p), P)
compile_shader = bind(GL, 'glCompileShader', None, U)
shader_iv = bind(GL, 'glGetShaderiv', None, U, U, C.POINTER(I))
shader_log = bind(GL, 'glGetShaderInfoLog', None, U, I, P, P)
create_program = bind(GL, 'glCreateProgram', U)
attach = bind(GL, 'glAttachShader', None, U, U)
link = bind(GL, 'glLinkProgram', None, U)
program_iv = bind(GL, 'glGetProgramiv', None, U, U, C.POINTER(I))
program_log = bind(GL, 'glGetProgramInfoLog', None, U, I, P, P)
use = bind(GL, 'glUseProgram', None, U)
uniform_location = bind(GL, 'glGetUniformLocation', I, U, C.c_char_p)
uniform2f = bind(GL, 'glUniform2f', None, I, F, F)
uniform1i = bind(GL, 'glUniform1i', None, I, I)
attribute = bind(GL, 'glGetAttribLocation', I, U, C.c_char_p)
gen_buffers = bind(GL, 'glGenBuffers', None, I, C.POINTER(U))
bind_buffer = bind(GL, 'glBindBuffer', None, U, U)
buffer_data = bind(GL, 'glBufferData', None, U, C.c_ssize_t, P, U)
enable_attribute = bind(GL, 'glEnableVertexAttribArray', None, U)
attribute_pointer = bind(GL, 'glVertexAttribPointer', None, U, I, U, U, I, P)
gen_vaos = bind(GL, 'glGenVertexArrays', None, I, C.POINTER(U))
bind_vao = bind(GL, 'glBindVertexArray', None, U)
gen_textures = bind(GL, 'glGenTextures', None, I, C.POINTER(U))
bind_texture = bind(GL, 'glBindTexture', None, U, U)
texture_parameter = bind(GL, 'glTexParameteri', None, U, U, I)
texture_image = bind(GL, 'glTexImage2D', None, U, I, I, I, I, I, U, U, P)
viewport = bind(GL, 'glViewport', None, I, I, I, I)
draw = bind(GL, 'glDrawArrays', None, U, I, I)
read = bind(GL, 'glReadPixels', None, I, I, I, I, U, U, P)
error = bind(GL, 'glGetError', U)
delete_shader = bind(GL, 'glDeleteShader', None, U)
delete_program = bind(GL, 'glDeleteProgram', None, U)

SHADERS = Path(__file__).resolve().parents[1] / 'res' / 'shaders'
FILTERS = [('sharp-bilinear-f.txt', ''), ('crt-scanlines-f.txt', ''),
           ('crt-lottes-f.txt', ''), ('crt-lottes-f.txt', '#define CRT_LOTTES_FAST\n')]


def checked(obj, getter, logger, flag):
    status = I()
    getter(obj, flag, C.byref(status))
    if not status.value:
        log = C.create_string_buffer(16384)
        logger(obj, len(log), None, log)
        raise AssertionError(log.value.decode())


def shader(kind, text):
    obj = create_shader(kind)
    strings = (C.c_char_p * 1)(text.encode())
    source(obj, 1, strings, None)
    compile_shader(obj)
    checked(obj, shader_iv, shader_log, 0x8B81)
    return obj


def run(version):
    display = platform(0x31DD, None, None)  # EGL_PLATFORM_SURFACELESS_MESA
    assert initialize(display, None, None)
    desktop = version == '330'
    assert api(0x30A2 if desktop else 0x30A0)
    attrs = (I * 13)(0x3033, 1, 0x3040, 8 if desktop else 4,
                     0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8, 0x3038)
    config, count = P(), I()
    assert choose(display, attrs, C.byref(config), 1, C.byref(count)) and count.value
    ctx_attrs = (I * 3)(0x3098, 3 if version != '100' else 2, 0x3038)
    ctx = context(display, config, None, ctx_attrs)
    surf = surface(display, config, (I * 5)(0x3057, 96, 0x3056, 96, 0x3038))
    assert ctx and surf and current(display, surf, surf, ctx)
    if desktop:
        vao = U()
        gen_vaos(1, C.byref(vao))
        bind_vao(vao)
    vertices = (F * 16)(-1, -1, 0, 0, 1, -1, 1, 0, -1, 1, 0, 1, 1, 1, 1, 1)
    vbo = U()
    gen_buffers(1, C.byref(vbo))
    bind_buffer(0x8892, vbo)
    buffer_data(0x8892, C.sizeof(vertices), vertices, 0x88E4)
    texture = U()
    gen_textures(1, C.byref(texture))
    bind_texture(0x0DE1, texture)
    for key, value in [(0x2801, 0x2600), (0x2800, 0x2600), (0x2802, 0x812F), (0x2803, 0x812F)]:
        texture_parameter(0x0DE1, key, value)
    ver = '' if version == '100' else '#version ' + version + '\n'
    vert_prefix = '#define in attribute\n#define out varying\n' if version == '100' else ''
    frag_prefix = ('#define in varying\n#define texture texture2D\n#define FRAGCOLOR gl_FragColor\n'
                   if version == '100' else 'out mediump vec4 FRAGCOLOR;\n')
    vert = shader(0x8B31, ver + vert_prefix + '#define POS pos\nin vec4 pos;\n' + (SHADERS / 'filter-v.txt').read_text())
    results = []
    for file, defines in FILTERS:
        frag = shader(0x8B30, ver + frag_prefix + '#define TEXTURE texture\nuniform sampler2D TEX;\n' + defines + (SHADERS / file).read_text())
        prog = create_program()
        attach(prog, vert)
        attach(prog, frag)
        link(prog)
        checked(prog, program_iv, program_log, 0x8B82)
        use(prog)
        uniform1i(uniform_location(prog, b'TEX'), 0)
        for name, offset in [(b'pos', 0), (b'texUV', 8)]:
            loc = attribute(prog, name)
            assert loc >= 0
            enable_attribute(loc)
            attribute_pointer(loc, 2, 0x1406, 0, 16, P(offset))
        # Resize the source and reapply srcPixels, as setImageSize does in-app.
        for size in (16, 32):
            pixels = (C.c_ubyte * (size * size * 4))(*[c for y in range(size) for x in range(size)
                       for c in ([255, 255, 255, 255] if (x // 4 + y // 4) % 2 else [0, 0, 0, 255])])
            texture_image(0x0DE1, 0, 0x1908, size, size, 0, 0x1908, 0x1401, pixels)
            uniform2f(uniform_location(prog, b'srcPixels'), size, size)
            viewport(0, 0, 96, 96)
            draw(0x0005, 0, 4)
            output = (C.c_ubyte * (96 * 96 * 4))()
            read(0, 0, 96, 96, 0x1908, 0x1401, output)
            assert error() == 0, (version, file)
            rgb = [output[i] for i in range(len(output)) if i % 4 != 3]
            assert max(rgb) > 100 and min(rgb) < 10, (version, file, 'blank/invalid output')
            assert all(output[i] == 255 for i in range(3, len(output), 4)), (file, 'alpha')
        results.append(bytes(output))
        delete_shader(frag)
        delete_program(prog)
        print(f'PASS GLSL {version}: {file} {defines.strip()} (compile, link, render, resize)', flush=True)
    assert len(set(results)) == len(FILTERS), 'filters must produce distinct images'
    delete_shader(vert)
    current(display, None, None, None)
    destroy_surface(display, surf)
    destroy_context(display, ctx)
    terminate(display)


if __name__ == '__main__':
    for version in ('100', '300 es', '330'):
        run(version)
