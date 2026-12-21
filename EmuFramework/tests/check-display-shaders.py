#!/usr/bin/env python3
"""Compile/link and render the display filters with Mesa EGL (no Python packages).

Run on Linux with libEGL.so.1 and libGL.so.1 installed. Exercises Imagine's
GLSL 100, 300 es and 330 compatibility prefixes on a surfaceless context and
runs every filter the way VideoImageEffect does: each pass of a multi-pass
effect renders into its own target, sized as its EffectDesc says, with the
same uniforms and texture units (ORIG, FEEDBACK, IMAGE, PASS0-3).
"""
import ctypes as C
import math
import struct
import zlib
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
current = bind(EGL, 'eglMakeCurrent', U, P, P, P, P)
destroy_context = bind(EGL, 'eglDestroyContext', U, P, P)
terminate = bind(EGL, 'eglTerminate', U, P)
create_shader = bind(GL, 'glCreateShader', U, U)
source = bind(GL, 'glShaderSource', None, U, I, C.POINTER(C.c_char_p), P)
compile_shader = bind(GL, 'glCompileShader', None, U)
shader_iv = bind(GL, 'glGetShaderiv', None, U, U, C.POINTER(I))
shader_log = bind(GL, 'glGetShaderInfoLog', None, U, I, P, P)
create_program = bind(GL, 'glCreateProgram', U)
attach = bind(GL, 'glAttachShader', None, U, U)
bind_attribute = bind(GL, 'glBindAttribLocation', None, U, U, C.c_char_p)
link = bind(GL, 'glLinkProgram', None, U)
program_iv = bind(GL, 'glGetProgramiv', None, U, U, C.POINTER(I))
program_log = bind(GL, 'glGetProgramInfoLog', None, U, I, P, P)
use = bind(GL, 'glUseProgram', None, U)
uniform_location = bind(GL, 'glGetUniformLocation', I, U, C.c_char_p)
uniform1f = bind(GL, 'glUniform1f', None, I, F)
uniform2f = bind(GL, 'glUniform2f', None, I, F, F)
uniform3f = bind(GL, 'glUniform3f', None, I, F, F, F)
uniform1i = bind(GL, 'glUniform1i', None, I, I)
gen_buffers = bind(GL, 'glGenBuffers', None, I, C.POINTER(U))
bind_buffer = bind(GL, 'glBindBuffer', None, U, U)
buffer_data = bind(GL, 'glBufferData', None, U, C.c_ssize_t, P, U)
enable_attribute = bind(GL, 'glEnableVertexAttribArray', None, U)
attribute_pointer = bind(GL, 'glVertexAttribPointer', None, U, I, U, U, I, P)
gen_vaos = bind(GL, 'glGenVertexArrays', None, I, C.POINTER(U))
bind_vao = bind(GL, 'glBindVertexArray', None, U)
gen_textures = bind(GL, 'glGenTextures', None, I, C.POINTER(U))
delete_textures = bind(GL, 'glDeleteTextures', None, I, C.POINTER(U))
bind_texture = bind(GL, 'glBindTexture', None, U, U)
active_texture = bind(GL, 'glActiveTexture', None, U)
texture_parameter = bind(GL, 'glTexParameteri', None, U, U, I)
texture_image = bind(GL, 'glTexImage2D', None, U, I, I, I, I, I, U, U, P)
gen_framebuffers = bind(GL, 'glGenFramebuffers', None, I, C.POINTER(U))
bind_framebuffer = bind(GL, 'glBindFramebuffer', None, U, U)
framebuffer_texture = bind(GL, 'glFramebufferTexture2D', None, U, U, U, U, I)
framebuffer_status = bind(GL, 'glCheckFramebufferStatus', U, U)
viewport = bind(GL, 'glViewport', None, I, I, I, I)
clear_color = bind(GL, 'glClearColor', None, F, F, F, F)
clear = bind(GL, 'glClear', None, U)
draw = bind(GL, 'glDrawArrays', None, U, I, I)
read = bind(GL, 'glReadPixels', None, I, I, I, I, U, U, P)
error = bind(GL, 'glGetError', U)
delete_shader = bind(GL, 'glDeleteShader', None, U)
delete_program = bind(GL, 'glDeleteProgram', None, U)
generate_mipmap = bind(GL, 'glGenerateMipmap', None, U)

SHADERS = Path(__file__).resolve().parents[1] / 'res' / 'shaders'
SOURCE_SIZES = (16, 32)
TEXTURE_2D, RGBA, UBYTE, FRAMEBUFFER = 0x0DE1, 0x1908, 0x1401, 0x8D40
# VideoImageEffect's texture units
ORIG_UNIT, FEEDBACK_UNIT, IMAGE_UNIT, PASS_UNIT0 = 1, 2, 3, 4


def p(f, d='', scale=(1, 1), linear=False, feedback=False, image=None, v='filter-v.txt', tiled=False):
    """One EffectDesc. scale='display' for a pass that follows the display,
    which the test stands in for with 3x its input. tiled: the image is a
    pattern tile sampled with REPEAT and trilinear mipmaps (imageTiled)."""
    return dict(f=f, d=d, scale=scale, linear=linear, feedback=feedback, image=image, v=v, tiled=tiled)


D = 'display'
NTSC = lambda q: [p('ntsc-adaptive-p0-f.txt', '#define NTSC_QUALITY %s\n' % q, (4, 1), linear=True),
                  p('ntsc-adaptive-p1-f.txt', '#define NTSC_QUALITY %s\n' % q, D)]
NEWPIXIE = [p('newpixie-accum-f.txt', feedback=True), p('newpixie-blur-f.txt', '', D, linear=True)]
CRT_GLOW = [p('crt-glow-blur-f.txt', '#define BLUR_HORIZONTAL\n', linear=True),
            p('crt-glow-blur-f.txt', '#define BLUR_VERTICAL\n', linear=True)]
BICUBIC = lambda b, c: [p('bicubic-f.txt', '#define BICUBIC_B %s\n#define BICUBIC_C %s\n' % (b, c), D)]

# Mirrors the effect descriptors in VideoImageEffect.cc
FILTERS = [
    ('sharp-bilinear', [p('sharp-bilinear-f.txt', '', D)]),
    ('crt-scanlines', [p('crt-scanlines-f.txt', '', D)]),
    ('crt-lottes', [p('crt-lottes-f.txt', '', D)]),
    ('crt-lottes fast', [p('crt-lottes-f.txt', '#define CRT_LOTTES_FAST\n', D)]),
    ('crt-lottes flat bloom', [p('crt-lottes-f.txt', '#define CRT_LOTTES_FLAT_BLOOM\n', D)]),
    ('dot-clear', [p('dot-clear-f.txt', '', D)]),
    ('aperture-grille', [p('aperture-grille-f.txt', '', D)]),
    ('slot-mask', [p('slot-mask-f.txt', '', D)]),
    ('lcd-grid', [p('lcd-grid-f.txt', '', (4, 4))]),
    ('pixel-grid', [p('pixel-grid-f.txt', '', (3, 3))]),
    ('composite', [p('composite-f.txt', '', D)]),
    ('dot', [p('dot-f.txt', '', D, image='dot-mask.png', tiled=True)]),
    ('dot diagonal', [p('dot-f.txt', '#define DOT_DIAGONAL\n', D, image='dot-diagonal-mask.png', tiled=True)]),
    ('dot cross', [p('dot-f.txt', '#define DOT_CROSS\n', D, image='dot-cross-mask.png', tiled=True)]),
    ('hq4x', [p('hq4x-f.txt', '', D)]),
    ('cartoon', [p('cartoon-f.txt', '', D)]),
    ('aa', [p('aa-f.txt', '', D)]),
    ('quilez', [p('quilez-f.txt', '', D)]),
    ('zfast-lcd', [p('zfast-lcd-f.txt', '', D, image='zfast-lcd-mask.png', tiled=True)]),
    ('lcd1x', [p('lcd1x-f.txt', '', D, image='lcd1x-mask.png', tiled=True)]),
    ('bloom', [p('bloom-f.txt', '', D)]),
    ('crt-hyllian', [p('crt-hyllian-f.txt', '', D)]),
    ('ddt', [p('ddt-f.txt', '', D)]),
    ('xbr-lv2', [p('xbr-lv2-f.txt', '', D)]),
    ('pixellate', [p('pixellate-f.txt', '', D)]),
    ('scanlines-dolphin', [p('scanlines-dolphin-f.txt', '', D)]),
    ('calibrator', [p('calibrator-f.txt', '', D)]),
    ('brightness', [p('brightness-f.txt')]),
    ('gamma', [p('gamma-f.txt')]),
    ('sharpen', [p('sharpen-f.txt')]),
    ('flip', [p('flip-f.txt')]),
    ('crt-lottes-2018', [p('crt-lottes-2018-f.txt', '', D)]),
    ('daltonize protanopia', [p('daltonize-f.txt', '#define DALTONIZE_TYPE 0\n')]),
    ('daltonize deuteranopia', [p('daltonize-f.txt', '#define DALTONIZE_TYPE 1\n')]),
    ('daltonize tritanopia', [p('daltonize-f.txt', '#define DALTONIZE_TYPE 2\n')]),
    ('deband', [p('deband-f.txt', '', D)]),
    ('film-grain', [p('film-grain-f.txt', '', D)]),
    ('lut trinitron rgb', [p('lut-f.txt', image='lut-trinitron-rgb.png')]),
    ('lut trinitron composite', [p('lut-f.txt', image='lut-trinitron-composite.png')]),
    ('scanlines-abs', [p('scanlines-abs-f.txt', '', D, image='scanlines-abs-mask.png', tiled=True)]),
    ('fxaa', [p('fxaa-f.txt')]),
    ('bicubic', BICUBIC('(1.0/3.0)', '(1.0/3.0)')),
    ('catmull-rom', BICUBIC('0.0', '0.5')),
    ('b-spline', BICUBIC('1.0', '0.0')),
    ('hermite', BICUBIC('0.0', '0.0')),
    ('crt-newpixie', NEWPIXIE + [p('newpixie-f.txt', '', D)]),
    ('crt-newpixie frame', NEWPIXIE + [p('newpixie-f.txt', '#define USE_FRAME\n', D,
                                         image='crt-newpixie-frame.png')]),
    ('super-xbr', [p('super-xbr-p0-f.txt'), p('super-xbr-p1-f.txt', '', (2, 2)),
                   p('super-xbr-p2-f.txt'), p('super-xbr-jinc2-f.txt', '', D)]),
    ('ntsc s-video', NTSC('0.0')),
    ('ntsc composite', NTSC('1.0')),
    ('ntsc rf', NTSC('2.0')),
    ('crt-tv', [p('crt-tv-f.txt', '', D)]),
    ('crt-tv soft', [p('crt-tv-f.txt', '#define CRT_TV_SOFT\n', D)]),
    ('crt-tv sharp', [p('crt-tv-f.txt', '#define CRT_TV_SHARP\n', D)]),
    ('crt-tv curved', CRT_GLOW + [p('crt-curved-f.txt', '', D)]),
    ('crt-tv curved flat', CRT_GLOW + [p('crt-curved-f.txt', '#define CRT_CURVED_FLAT\n', D)]),
]
# Frames to run: feedback and frame-counter effects are checked past their first frame
FRAMES = 3


def read_png(path):
    """8-bit, non-interlaced RGB/RGBA/grey PNG -> (RGBA bytes, (w, h))."""
    data = path.read_bytes()
    assert data[:8] == b'\x89PNG\r\n\x1a\n', path
    pos, idat, palette = 8, b'', None
    while pos < len(data):
        length, kind = struct.unpack('>I4s', data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if kind == b'IHDR':
            w, h, depth, ctype, _comp, _filt, interlace = struct.unpack('>IIBBBBB', body)
            assert depth == 8 and interlace == 0, (path, depth, interlace)
        elif kind == b'PLTE':
            palette = body
        elif kind == b'IDAT':
            idat += body
        pos += 12 + length
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    raw = zlib.decompress(idat)
    stride = w * channels
    rows, prev = [], bytearray(stride)
    for y in range(h):
        kind = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            a = line[x - channels] if x >= channels else 0
            b = prev[x]
            c = prev[x - channels] if x >= channels else 0
            if kind == 1:
                line[x] = (line[x] + a) & 255
            elif kind == 2:
                line[x] = (line[x] + b) & 255
            elif kind == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif kind == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(bytes(line))
        prev = line
    out = bytearray()
    for line in rows:
        for x in range(w):
            px = line[x * channels:(x + 1) * channels]
            if ctype == 0:
                out += bytes((px[0], px[0], px[0], 255))
            elif ctype == 2:
                out += px + b'\xff'
            elif ctype == 3:
                out += palette[px[0] * 3:px[0] * 3 + 3] + b'\xff'
            elif ctype == 4:
                out += bytes((px[0], px[0], px[0], px[1]))
            else:
                out += px
    return bytes(out), (w, h)


def checked(obj, getter, logger, flag, what):
    status = I()
    getter(obj, flag, C.byref(status))
    if not status.value:
        log = C.create_string_buffer(32768)
        logger(obj, len(log), None, log)
        raise AssertionError(what + '\n' + log.value.decode(errors='replace'))


def shader(kind, text, what):
    obj = create_shader(kind)
    strings = (C.c_char_p * 1)(text.encode())
    source(obj, 1, strings, None)
    compile_shader(obj)
    checked(obj, shader_iv, shader_log, 0x8B81, what)
    return obj


def texture(w, h, data=None, linear=False):
    tex = U()
    gen_textures(1, C.byref(tex))
    bind_texture(TEXTURE_2D, tex)
    filt = 0x2601 if linear else 0x2600
    for key, value in [(0x2801, filt), (0x2800, filt), (0x2802, 0x812F), (0x2803, 0x812F)]:
        texture_parameter(TEXTURE_2D, key, value)
    texture_image(TEXTURE_2D, 0, RGBA, w, h, 0, RGBA, UBYTE, data)
    return tex.value


def free_textures(names):
    arr = (U * len(names))(*names)
    delete_textures(len(names), arr)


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


def test_pattern(size):
    """Black and white blocks (every filter must keep both ends) plus colour
    ramps, asymmetric so a flip or a colour change always shows."""
    out = []
    for y in range(size):
        for x in range(size):
            if (x // 4 + y // 4) % 2:
                out += [255, 255, 255, 255] if x < size // 2 else [(x * 37) & 255, (y * 23) & 255, 200, 255]
            else:
                out += [0, 0, 0, 255] if y < size // 2 else [(x * 11) & 255, 64, (y * 29) & 255, 255]
    return out


class Chain:
    def __init__(self, ctx, passes, label):
        self.ctx, self.label = ctx, label
        self.passes = []
        for i, d in enumerate(passes):
            what = '%s pass %d (%s %s) [GLSL %s]' % (label, i, d['f'], d['d'].strip(), ctx.version)
            vert = shader(0x8B31, ctx.vert_prefix + '#define POS pos\nin vec4 pos;\n' +
                          (SHADERS / d['v']).read_text(), 'vertex ' + what)
            frag = shader(0x8B30, ctx.frag_prefix + '#define TEXTURE texture\nuniform sampler2D TEX;\n' +
                          d['d'] + (SHADERS / d['f']).read_text(), 'fragment ' + what)
            prog = create_program()
            attach(prog, vert)
            attach(prog, frag)
            bind_attribute(prog, 0, b'pos')
            bind_attribute(prog, 1, b'texUV')
            link(prog)
            checked(prog, program_iv, program_log, 0x8B82, 'link ' + what)
            delete_shader(vert)
            delete_shader(frag)
            image = None
            if d['image']:
                pixels, (w, h) = read_png(SHADERS / d['image'])
                image = texture(w, h, (C.c_ubyte * len(pixels)).from_buffer_copy(pixels), True)
                if d['tiled']:
                    for key in (0x2802, 0x2803):
                        texture_parameter(TEXTURE_2D, key, 0x2901)  # REPEAT
                    texture_parameter(TEXTURE_2D, 0x2801, 0x2703)  # LINEAR_MIPMAP_LINEAR
                    generate_mipmap(TEXTURE_2D)
            self.passes.append(dict(desc=d, prog=prog, image=image))

    def run(self, pixels, size, frames):
        src = texture(size, size, pixels)
        made = [src]
        inp = (size, size)
        last = len(self.passes) - 1
        for i, st in enumerate(self.passes):
            d = st['desc']
            tgt = (inp[0] * 3, inp[1] * 3) if d['scale'] == D else (inp[0] * d['scale'][0], inp[1] * d['scale'][1])
            feedback = d['feedback'] and i != last
            linear = d['linear'] and i != last
            st.update(inp=inp, tgt=tgt, feedback=feedback, cur=0, clear=feedback,
                      targets=[texture(tgt[0], tgt[1], None, linear) for _ in range(2 if feedback else 1)])
            made += st['targets']
            inp = tgt
        for frame in range(frames):
            input_tex = src
            for i, st in enumerate(self.passes):
                prog = st['prog']
                use(prog)
                if st['feedback']:
                    st['cur'] ^= 1
                    if st['clear']:
                        bind_framebuffer(FRAMEBUFFER, self.ctx.fbo)
                        framebuffer_texture(FRAMEBUFFER, 0x8CE0, TEXTURE_2D, st['targets'][st['cur'] ^ 1], 0)
                        clear_color(0, 0, 0, 1)
                        clear(0x4000)
                        st['clear'] = False

                def u2(name, v):
                    loc = uniform_location(prog, name)
                    if loc >= 0:
                        uniform2f(loc, float(v[0]), float(v[1]))

                def sampler(name, unit, tex):
                    loc = uniform_location(prog, name)
                    if loc >= 0:
                        uniform1i(loc, unit)
                        active_texture(0x84C0 + unit)
                        bind_texture(TEXTURE_2D, tex)
                        active_texture(0x84C0)

                inp, tgt = st['inp'], st['tgt']
                u2(b'srcPixels', inp)
                u2(b'srcTexelDelta', (1 / inp[0], 1 / inp[1]))
                u2(b'srcTexelHalfDelta', (0.5 / inp[0], 0.5 / inp[1]))
                u2(b'targetPixels', tgt)
                u2(b'origPixels', (size, size))
                loc = uniform_location(prog, b'frameCount')
                if loc >= 0:
                    uniform1f(loc, float(frame))
                # VideoImageEffect::Tuning, as the app sets it (1 = as designed)
                loc = uniform_location(prog, b'crtTuning')
                if loc >= 0:
                    uniform3f(loc, 1.0, 1.0, 1.0)
                loc = uniform_location(prog, b'TEX')
                if loc >= 0:
                    uniform1i(loc, 0)
                sampler(b'ORIG', ORIG_UNIT, src)
                if st['feedback']:
                    sampler(b'FEEDBACK', FEEDBACK_UNIT, st['targets'][st['cur'] ^ 1])
                if st['image']:
                    sampler(b'IMAGE', IMAGE_UNIT, st['image'])
                for n in range(min(i, 4)):
                    sampler(b'PASS%d' % n, PASS_UNIT0 + n, self.passes[n]['targets'][self.passes[n]['cur']])
                    u2(b'pass%dPixels' % n, self.passes[n]['tgt'])
                out = st['targets'][st['cur']]
                bind_framebuffer(FRAMEBUFFER, self.ctx.fbo)
                framebuffer_texture(FRAMEBUFFER, 0x8CE0, TEXTURE_2D, out, 0)
                assert framebuffer_status(FRAMEBUFFER) == 0x8CD5, (self.label, 'incomplete FBO')
                viewport(0, 0, tgt[0], tgt[1])
                clear_color(0, 0, 0, 1)
                clear(0x4000)
                active_texture(0x84C0)
                bind_texture(TEXTURE_2D, input_tex)
                bind_buffer(0x8892, self.ctx.vbo)
                for idx in (0, 1):
                    enable_attribute(idx)
                    attribute_pointer(idx, 2, 0x1406, 0, 16, P(idx * 8))
                draw(0x0005, 0, 4)
                input_tex = out
        tw, th = self.passes[-1]['tgt']
        output = (C.c_ubyte * (tw * th * 4))()
        read(0, 0, tw, th, RGBA, UBYTE, output)
        assert error() == 0, (self.label, self.ctx.version, 'GL error')
        free_textures(made)
        return output, (tw, th)

    def free(self):
        for st in self.passes:
            delete_program(st['prog'])
            if st['image']:
                free_textures([st['image']])


class Context:
    def __init__(self, version):
        self.version = version
        self.display = platform(0x31DD, None, None)  # EGL_PLATFORM_SURFACELESS_MESA
        assert initialize(self.display, None, None)
        desktop = version == '330'
        assert api(0x30A2 if desktop else 0x30A0)
        attrs = (I * 13)(0x3033, 0, 0x3040, 8 if desktop else 4,
                         0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8, 0x3038)
        config, count = P(), I()
        assert choose(self.display, attrs, C.byref(config), 1, C.byref(count)) and count.value
        if desktop:
            ctx_attrs = (I * 7)(0x3098, 3, 0x30FB, 3, 0x30FD, 1, 0x3038)  # 3.3 core
        else:
            ctx_attrs = (I * 3)(0x3098, 3 if version != '100' else 2, 0x3038)
        self.ctx = context(self.display, config, None, ctx_attrs)
        assert self.ctx and current(self.display, None, None, self.ctx)
        if desktop:
            vao = U()
            gen_vaos(1, C.byref(vao))
            bind_vao(vao)
        vertices = (F * 16)(-1, -1, 0, 0, 1, -1, 1, 0, -1, 1, 0, 1, 1, 1, 1, 1)
        vbo = U()
        gen_buffers(1, C.byref(vbo))
        self.vbo = vbo.value
        bind_buffer(0x8892, vbo)
        buffer_data(0x8892, C.sizeof(vertices), vertices, 0x88E4)
        fbo = U()
        gen_framebuffers(1, C.byref(fbo))
        self.fbo = fbo.value
        ver = '' if version == '100' else '#version ' + version + '\n'
        self.vert_prefix = ver + ('#define in attribute\n#define out varying\n' if version == '100' else '')
        self.frag_prefix = ver + ('#define in varying\n#define texture texture2D\n#define FRAGCOLOR gl_FragColor\n'
                                  if version == '100' else 'out mediump vec4 FRAGCOLOR;\n')

    def close(self):
        current(self.display, None, None, None)
        destroy_context(self.display, self.ctx)
        terminate(self.display)


def run(version):
    ctx = Context(version)
    results = []
    for label, passes in FILTERS:
        chain = Chain(ctx, passes, label)
        # Resize the source and rerun, as setImageSize does in-app
        for size in SOURCE_SIZES:
            pixels = (C.c_ubyte * (size * size * 4))(*test_pattern(size))
            if label == 'dot-clear':
                palette = [(0, 0, 0), (32, 32, 32), (128, 128, 128), (255, 255, 255),
                           (255, 0, 0), (0, 255, 0), (0, 0, 255), (200, 140, 60)]
                pixels = (C.c_ubyte * (size * size * 4))(*[c for y in range(size) for x in range(size)
                           for c in (*palette[(x // 4 + y // 4) % len(palette)], 255)])
            output, _extent = chain.run(pixels, size, 1 if label == 'dot-clear' else FRAMES)
            rgb = [output[i] for i in range(len(output)) if i % 4 != 3]
            assert max(rgb) > 100 and min(rgb) < 10, (version, label, 'blank/invalid output', max(rgb), min(rgb))
            assert all(output[i] == 255 for i in range(3, len(output), 4)), (label, 'alpha')
            if label == 'dot-clear':
                check_dot_reference(pixels, size, output)
        results.append(bytes(output))
        chain.free()
        print(f'PASS GLSL {version}: {label} ({len(passes)} pass{"es" if len(passes) > 1 else ""}; '
              'compile, link, render, resize)', flush=True)
    if len(set(results)) != len(FILTERS):
        seen = {}
        for (label, _passes), data in zip(FILTERS, results):
            seen.setdefault(data, []).append(label)
        dupes = [v for v in seen.values() if len(v) > 1]
        raise AssertionError('filters must produce distinct images: %r' % dupes)
    ctx.close()


if __name__ == '__main__':
    for version in ('100', '300 es', '330'):
        run(version)
