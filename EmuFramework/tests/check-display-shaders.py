#!/usr/bin/env python3
"""Compile/link and render the display filters with Mesa EGL (no Python packages).

Run on Linux with libEGL.so.1 and libGL.so.1 installed. Exercises Imagine's
GLSL 100, 300 es and 330 compatibility prefixes on a surfaceless context.
"""
import ctypes as C
import math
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
SOURCE_SIZES = (16, 32)

# (fragment shader, extra defines, render target scale from its EffectDesc)
FILTERS = [('sharp-bilinear-f.txt', '', 3), ('crt-scanlines-f.txt', '', 3),
           ('crt-lottes-f.txt', '', 3), ('crt-lottes-f.txt', '#define CRT_LOTTES_FAST\n', 3),
           ('dot-clear-f.txt', '', 3),
           ('aperture-grille-f.txt', '', 3), ('slot-mask-f.txt', '', 3), ('lcd-grid-f.txt', '', 4),
           ('pixel-grid-f.txt', '', 3), ('composite-f.txt', '', 3),
           ('dot-f.txt', '', 3), ('dot-f.txt', '#define DOT_DIAGONAL\n', 3),
           ('dot-f.txt', '#define DOT_CROSS\n', 3), ('hq4x-f.txt', '', 3), ('cartoon-f.txt', '', 3),
           ('aa-f.txt', '', 3), ('quilez-f.txt', '', 3), ('zfast-lcd-f.txt', '', 3),
           ('lcd1x-f.txt', '', 3), ('bloom-f.txt', '', 3)]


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


# Reference for the original three-pass Dot-clear.glslp defaults at 3x.
# Evaluate in double precision, including the first sRGB8 render target,
# independently of GLSL interpolation/precision and the inlined GPU pass.
def check_dot_reference(pixels, size, output):
    extent = size * 3
    tint = (1745.0425298314172 / (7500 - 2666.3474220535695) + 0.55995389139931482,
            1216.6168361476490 / (7500 - 2173.1012343082230) + 0.70381203140554553,
            -8257.7997278925690 / (7500 + 2575.2827530017594) + 1.8993753891711275)
    weights = (0.2126, 0.7152, 0.0722)
    max_error = 0
    for y in range(extent):
        for x in range(extent):
            start = ((y // 3) * size + x // 3) * 4
            src = [max(0.0, min(1.0, (pixels[start + c] / 255.0 - 0.02) / 0.98)) for c in range(3)]
            adjusted = [src[c] * max(0.0, min(1.0, tint[c])) for c in range(3)]
            gain = sum(a * b for a, b in zip(src, weights)) / max(sum(a * b for a, b in zip(adjusted, weights)), 1e-5)
            distance = math.hypot(x % 3 - 1, y % 3 - 1)
            for c in range(3):
                color = (adjusted[c] * gain) ** 2.2
                srgb = color * 12.92 if color <= 0.0031308 else 1.055 * color ** (1 / 2.4) - 0.055
                srgb = math.floor(min(1.0, max(0.0, srgb)) * 255 + 0.5) / 255
                color = srgb / 12.92 if srgb <= 0.04045 else ((srgb + 0.055) / 1.055) ** 2.4
                amplitude = math.sqrt(color)
                radius = (amplitude * 0.7 + 0.3) * 1.5 * 1.1
                coverage = (radius - distance + 0.5 if distance > 0.1 else
                            (2 * radius - min(1.0, max(0.0, 2 * radius - 1))) * 2 * radius)
                coverage = min(1.0, max(0.0, coverage))
                dot_color = coverage * (amplitude / (amplitude * 0.7 + 0.3)) ** 2
                mixed = color * 0.3 + dot_color * 0.7
                value = mixed * 12.9232102 if mixed < 0.00313 else 1.055 * mixed ** 0.4166 - 0.055
                expected = math.floor(min(1.0, max(0.0, value)) * 255 + 0.5)
                max_error = max(max_error, abs(output[(y * extent + x) * 4 + c] - expected))
    assert max_error <= 4, ('Dot Clear differs from original preset defaults', max_error)
    print(f'  Dot Clear original-preset reference: max channel error {max_error}/255', flush=True)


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
    # Must hold the largest filter output: biggest source size times the
    # biggest render target scale any filter asks for.
    extent_max = max(SOURCE_SIZES) * max(scale for _f, _d, scale in FILTERS)
    surf = surface(display, config, (I * 5)(0x3057, extent_max, 0x3056, extent_max, 0x3038))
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
    for file, defines, scale in FILTERS:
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
        for size in SOURCE_SIZES:
            pixels = (C.c_ubyte * (size * size * 4))(*[c for y in range(size) for x in range(size)
                       for c in ([255, 255, 255, 255] if (x // 4 + y // 4) % 2 else [0, 0, 0, 255])])
            if file == 'dot-clear-f.txt':
                palette = [(0, 0, 0), (32, 32, 32), (128, 128, 128), (255, 255, 255),
                           (255, 0, 0), (0, 255, 0), (0, 0, 255), (200, 140, 60)]
                pixels = (C.c_ubyte * (size * size * 4))(*[c for y in range(size) for x in range(size)
                           for c in (*palette[(x // 4 + y // 4) % len(palette)], 255)])
            texture_image(0x0DE1, 0, 0x1908, size, size, 0, 0x1908, 0x1401, pixels)
            uniform2f(uniform_location(prog, b'srcPixels'), size, size)
            extent = size * scale
            # display-following effects size their edges from the target
            target_loc = uniform_location(prog, b'targetPixels')
            if target_loc >= 0:
                uniform2f(target_loc, extent, extent)
            viewport(0, 0, extent, extent)
            draw(0x0005, 0, 4)
            output = (C.c_ubyte * (extent * extent * 4))()
            read(0, 0, extent, extent, 0x1908, 0x1401, output)
            assert error() == 0, (version, file)
            rgb = [output[i] for i in range(len(output)) if i % 4 != 3]
            assert max(rgb) > 100 and min(rgb) < 10, (version, file, 'blank/invalid output')
            assert all(output[i] == 255 for i in range(3, len(output), 4)), (file, 'alpha')
            if file == 'dot-clear-f.txt':
                check_dot_reference(pixels, size, output)
        results.append(bytes(output))
        delete_shader(frag)
        delete_program(prog)
        print(f'PASS GLSL {version}: {file} {defines.strip()} (compile, link, render, resize)', flush=True)
    if len(set(results)) != len(FILTERS):
        seen = {}
        for (file, defines, _scale), data in zip(FILTERS, results):
            seen.setdefault(data, []).append(file + ' ' + defines.strip())
        dupes = [v for v in seen.values() if len(v) > 1]
        raise AssertionError('filters must produce distinct images: %r' % dupes)
    delete_shader(vert)
    current(display, None, None, None)
    destroy_surface(display, surf)
    destroy_context(display, ctx)
    terminate(display)


if __name__ == '__main__':
    for version in ('100', '300 es', '330'):
        run(version)
