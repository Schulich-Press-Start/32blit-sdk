#!/usr/bin/env python3
"""Generate the original Amberwell Courtyard art and audio (Python 3.9+, stdlib only)."""

import argparse
import io
import json
import math
from pathlib import Path
import shlex
import struct
import wave
import zlib

ROOT = Path(__file__).resolve().parent
TAU = 2 * math.pi
# Both actors together; the SDK's default limit for a scene is 2048.
SKIN_VERTEX_BUDGET = 1000
FILES = {}

# The clips turn whole arms and legs. Ribs, forearms, shins and feet only move when a ragdoll folds them.
BONES = ('base', 'chest', 'ribs', 'right_arm', 'left_arm', 'right_forearm', 'left_forearm',
         'right_leg', 'left_leg', 'right_shin', 'left_shin', 'right_foot', 'left_foot', 'head', 'mantle')
(BASE, CHEST, RIBS, R_ARM, L_ARM, R_FOREARM, L_FOREARM,
 R_LEG, L_LEG, R_SHIN, L_SHIN, R_FOOT, L_FOOT, HEAD, MANTLE) = range(len(BONES))


def descriptor(name, rows):
    # Compact rows keep generated assets practical to inspect in a text editor.
    fields = [f'{json.dumps(key)}: ' + ('[\n    ' + ',\n    '.join(map(json.dumps, value)) + '\n  ]'
              if isinstance(value, list) and value and isinstance(value[0], (dict, list))
              else json.dumps(value)) for key, value in rows.items()]
    FILES[name] = ('{\n  ' + ',\n  '.join(fields) + '\n}\n').encode()


def asset(kind, name, suffix):
    return f'assets/{kind}/{name}.{suffix}'


def texture(name, w, h, pixel, alpha=False):
    def chunk(tag, data):
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))
    # Stored, not compressed: zlib versions compress differently, and --check compares bytes.
    rows = b''.join(b'\0' + bytes(c for x in range(w) for c in pixel(x, y)) for y in range(h))
    FILES[asset('texture', name, 'png')] = (b'\x89PNG\r\n\x1a\n' +
        chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6 if alpha else 2, 0, 0, 0)) +
        chunk(b'IDAT', zlib.compress(rows, 0)) + chunk(b'IEND', b''))


def material(name, color=(255, 255, 255), image=None):
    rows = {'version': 1, 'color': color}
    if image:
        rows['texture'] = asset('texture', image, 'png')
    descriptor(asset('material', name, 'material.json'), rows)


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def cross(a, b):
    x, y, z = a
    u, v, w = b
    return y * w - z * v, z * u - x * w, x * v - y * u


def shade(rgb, factor):
    return tuple(min(255, round(c * factor)) for c in rgb)


class Mesh:
    def __init__(self, skinned=False):
        self.vertices, self.colors, self.indices = [], [], []
        self.skin = [] if skinned else None

    def vertex(self, point, normal, uv, color, bone, weights=None):
        index = len(self.vertices)
        self.vertices.append([round(v, 6) for v in (*point, *normal, *uv)])
        self.colors.append(color)
        if self.skin is not None:
            self.skin.append(weights if weights is not None else (bone, 255, bone, 0))
        return index

    def face(self, points, uv, color, normal=None, bone=0, colors=None, weights=None):
        if normal is None:
            normal = cross(sub(points[1], points[0]), sub(points[2], points[0]))
            mag = math.sqrt(sum(v * v for v in normal))
            normal = tuple(v / mag for v in normal)
        reverse = sum(a * b for a, b in zip(normal, cross(sub(points[1], points[0]),
                      sub(points[2], points[0])))) < 0
        start = len(self.vertices)
        for i, (p, t) in enumerate(zip(points, uv)):
            self.vertex(p, normal, t, colors[i] if colors else color, bone, weights[i] if weights else None)
        for i in range(1, len(points) - 1):
            self.indices += [start, start + i + 1, start + i] if reverse else [start, start + i, start + i + 1]

    def box(self, at, size, color, bone=0, repeats=(1,1,1)):
        for axis in range(3):
            u, v = (axis + 1) % 3, (axis + 2) % 3
            U, V = size[u]*repeats[u], size[v]*repeats[v]
            uv = [(0,0), (U,0), (U,V), (0,V)]
            for side in (-1, 1):
                normal = [0, 0, 0]
                normal[axis] = side
                pts = []
                for a, b in [(-1, -1), (1, -1), (1, 1), (-1, 1)]:
                    p = list(at)
                    p[axis] += side * size[axis] / 2
                    p[u] += a * size[u] / 2
                    p[v] += b * size[v] / 2
                    pts.append(p)
                self.face(pts, uv, shade(color, (0.89, 0.98, 0.84)[axis] if side < 0 else (0.95, 1, 0.92)[axis]), normal, bone)

    def profile(self, at, rings, sides, color, *, depth=1, closed=True):
        """Sweep (height, radius) rings; a closed sweep can include an inset basin."""
        x, y, z = at
        def point(ring, i):
            h, r = ring
            a = (i + 0.5) * TAU / sides
            return x + r * math.cos(a), y + h, z + r * depth * math.sin(a)
        for (a, r), (b, s) in zip(rings, rings[1:] + rings[:1] if closed else rings[1:]):
            for i in range(sides):
                pts = [point((a, r), i), point((b, s), i), point((b, s), i+1), point((a, r), i+1)]
                # With this sweep order an ascending outer segment faces away from the axis.
                c = shade(color, (0.90 + 0.08 * (i % 3) / 2) * (1 if b >= a else 0.86))
                self.face(pts, [(0, 0), (0, 1), (1, 1), (1, 0)], c)
        if not closed:
            for ring, sign in ((rings[0], -1), (rings[-1], 1)):
                self.face([point(ring, i) for i in range(sides)],
                          [(.5 + .5 * math.cos(i*TAU/sides), .5 + .5 * math.sin(i*TAU/sides)) for i in range(sides)],
                          shade(color, .86 if sign < 0 else 1), (0, sign, 0))

    def actor_shell(self, at, rings, sides, bone, *, joints=(), blend_hips=False):
        """Closed tapered shell; share skin vertices across faces except at the UV seam and caps.

        `joints` lists (height, lower bone) from the top down. Each needs a ring at its height to bend."""
        x,y,z = at
        def weight(height):
            if blend_hips and height <= .18:
                return (CHEST,140,BASE,115)
            owner = bone
            for joint,lower in joints:
                if height == joint:
                    return (owner,128,lower,127)
                if height > joint:
                    break
                owner = lower
            return (owner,255,owner,0)

        def sample(ring, i):
            h,rx,rz,shift,_ = ring
            angle = (i % sides + .5)*TAU/sides
            c,s = math.cos(angle),math.sin(angle)
            nx,nz = c/rx,s/rz
            length = math.hypot(nx,nz)
            return (x+rx*c,y+h,z+shift+rz*s), (nx/length,0,nz/length)

        start = len(self.vertices)
        for k,ring in enumerate(rings):
            for i in range(sides+1):
                p,n = sample(ring,i)
                color = shade(ring[-1], .93 + .07*(1+n[2])/2)
                self.vertex(p,n,(i/sides,k/(len(rings)-1)),color,bone,weight(ring[0]))
        stride = sides+1
        for k in range(len(rings)-1):
            for i in range(sides):
                a = start + k*stride + i
                b = a + stride
                self.indices.extend((a,b,b+1,a,b+1,a+1))
        for ring,side in ((rings[0],-1),(rings[-1],1)):
            points = [sample(ring,i)[0] for i in range(sides)]
            uv = [(.5+.5*math.cos(i*TAU/sides),.5+.5*math.sin(i*TAU/sides)) for i in range(sides)]
            self.face(points,uv,shade(ring[-1],.86 if side < 0 else 1),(0,side,0),bone,
                      weights=[weight(ring[0])]*sides)

    def save(self, name):
        vertices, colors, indices = self.vertices, self.colors, self.indices
        if self.skin is not None:
            # The native skinner gathers each primitive in first-use order. Write the single
            # draw's streams in that same order, including its initial colors and normals.
            order = list(dict.fromkeys(indices))
            remap = {before: after for after,before in enumerate(order)}
            vertices = [vertices[i] for i in order]
            colors = [colors[i] for i in order]
            indices = [remap[i] for i in indices]
        rows = {'version': 1, 'vertices': vertices, 'colors': colors,
                'primitives': [{'name': name, 'indices': indices}]}
        if self.skin is not None:
            rows['skin'] = [self.skin[i] for i in order]
        descriptor(asset('mesh', name, 'mesh.json'), rows)


def checker(x, y, seed):
    return ((x * 139 + y * 183 + x * y * 37 + seed * 101) ^ (x * 971 + y * 69)) % 17


def images():
    def paver(x, y):
        u = (x + (y // 8) * 8) % 16
        v = y % 8
        n = checker(x, y, 4)
        return ((140+n, 131+n, 123+n) if (u == 0 or v == 0) else
                (224+n, 215+n, 204+n) if u == 1 or v == 1 else (200+n, 193+n, 182+n))

    def brick(x, y):
        u = (x + (y // 8) * 8) % 16
        n = checker(x, y, 5)
        return (160+n, 145+n, 134+n) if not u or y % 8 == 0 else (222+n, 209+n, 196+n)

    def ripples(x, y):
        a, b = x * TAU / 32, y * TAU / 32
        ridge = math.sin(3*b + 1.25*math.sin(2*a) + .55*math.sin(a + b))
        crest = math.sin(5*a - b) >= -.35
        return (255, 255, 244) if ridge > .88 and crest else (205, 235, 250) if ridge > .55 else (169, 210, 244)

    def cloth(x, y):
        n = checker(x, y, 7)
        v = 204 + n + (23 if (x+y) % 5 == 0 else 0)
        return (v, v, v)

    def spark(x, y):
        x, y = abs(2*x - 31), abs(2*y - 31)
        mid = x + y < 9 or (min(x, y) <= 3 and max(x, y) < 27 - 4*min(x, y))
        ring = 16 < x + y < 24 and abs(x-y) < 7
        return (255, 255 if mid else 194, 215 if mid else 100, 255 if mid or ring else 0)

    texture('paver', 32, 32, paver)
    texture('brick', 32, 32, brick)
    texture('ripples', 32, 32, ripples)
    texture('cloth', 16, 16, cloth)
    texture('spark', 32, 32, spark, True)
    for name in ('paver', 'brick', 'ripples', 'cloth'):
        material(name, image=name)
    material('vertex')


def courtyard():
    # Tessellated pavers keep affine texture bending local. The solid outer shell is culled.
    gold, stone, dark = (211, 165, 121), (175, 118, 100), (121, 71, 72)
    floor = Mesh()
    for x in range(-7, 7):
        for z in range(-6, 6):
            pts = [(x,0,z), (x,0,z+1), (x+1,0,z+1), (x+1,0,z)]
            colors = [shade(gold, .77 + .17*(7-p[0])/14 + .045*checker(int(p[0]), int(p[2]), 2)/16) for p in pts]
            floor.face(pts, [(0,0),(0,1),(1,1),(1,0)], gold, (0,1,0), colors=colors)
    uv = [(0,0),(0,1),(1,1),(1,0)]
    floor.face([(-7,-.22,-6),(-7,-.22,6),(7,-.22,6),(7,-.22,-6)], uv, gold, (0,-1,0))
    for a,b,n in [((-7,-6),(-7,6),(-1,0,0)), ((7,-6),(7,6),(1,0,0)),
                  ((-7,-6),(7,-6),(0,0,-1)), ((-7,6),(7,6),(0,0,1))]:
        floor.face([(a[0],-.22,a[1]),(a[0],0,a[1]),(b[0],0,b[1]),(b[0],-.22,b[1])], uv, gold, n)
    floor.save('pavement')

    wall = Mesh()
    wall.box((0,0,0), (1,1,1), stone, repeats=(12,2,1))
    wall.save('wall_block')
    arcade = Mesh()
    for x in [-5.7, -2.85, 0, 2.85, 5.7]:
        arcade.box((x,.25,0), (.76,.5,.75), dark)
        arcade.box((x,1.3,0), (.45,1.8,.55), stone)
        arcade.box((x,2.18,0), (.66,.22,.71), gold)
    for x in [-4.275, -1.425, 1.425, 4.275]:
        for i in range(8):
            a, b = i*math.pi/8, (i+1)*math.pi/8 - .017
            face = [(x+r*math.cos(t), 2.18+r*math.sin(t)) for r,t in ((1.21,a),(1.21,b),(.97,b),(.97,a))]
            color = gold if i in (3, 4) else stone
            for depth in (-.34,.34):
                arcade.face([(u,v,depth) for u,v in face], [(0,0),(1,0),(1,1),(0,1)],
                            color, (0,0,1 if depth > 0 else -1))
            for j in range(4):
                u,v = face[j]
                U,V = face[(j+1)%4]
                arcade.face([(u,v,.34),(u,v,-.34),(U,V,-.34),(U,V,.34)], [(0,0),(0,1),(1,1),(1,0)], shade(color,.8))
    arcade.save('arcade')

    fountain = Mesh()
    fountain.profile((0,0,0), [(0,1.73),(.16,1.86),(.50,1.75),(.61,1.79),(.66,1.71),
                                (.66,1.49),(.51,1.46),(.20,1.42),(.18,.22),(0,.22)], 12, (209,160,119))
    fountain.profile((0,0,0), [(.12,.43),(.36,.43),(.51,.28),(1.14,.20),
                                (1.24,.47),(1.38,.50),(1.44,.43)], 8, (170,130,117), closed=False)
    fountain.profile((0,0,0), [(1.40,.17),(1.69,.13),(1.81,.035)], 6, (255,202,111), closed=False)
    fountain.save('fountain')

    water = Mesh()
    outer, feather, deep = (209,251,238), (104,207,189), (54,130,163)
    rings = [(1.47,outer), (1.31,feather), (.70,deep), (.28,feather)]
    for (r, c), (s, d) in zip(rings, rings[1:]):
        for i in range(12):
            a, b = (i+.5)*TAU/12, (i+1.5)*TAU/12
            pts = [(R*math.cos(t),.553,R*math.sin(t)) for R,t in [(r,a),(r,b),(s,b),(s,a)]]
            water.face(pts, [(x*.85,z*.85) for x,_,z in pts], c, (0,1,0), colors=[c,c,d,d])
    water.save('water')

    stream = Mesh()
    for i in range(6):
        a = i * TAU / 6
        for k in range(4):
            def point(t, width):
                r = .32 + .80*t
                return math.cos(a)*r - math.sin(a)*width, 1.32 + .28*t - 1.045*t*t, math.sin(a)*r + math.cos(a)*width
            t, u = k/4, (k+1)/4
            stream.face([point(t,-.024),point(t,.024),point(u,.015),point(u,-.015)],
                        [(0,t*3),(1,t*3),(1,u*3),(0,u*3)], (170,237,228))
    stream.save('stream')

    planter = Mesh()
    planter.profile((0,0,0), [(0,.33),(.09,.45),(.61,.55),(.68,.53),(.71,.48),(.71,.39),(.5,.36),(0,.27)],
                    7, (152,92,81))
    planter.profile((0,0,0), [(.54,.075),(1.40,.07)], 5, (102,75,63), closed=False)
    for x,y,z,r,c in [(0,.9,0,.39,(100,130,103)), (.12,1.05,.05,.38,(130,151,108)),
                      (-.15,1.22,-.07,.35,(137,159,113)), (.04,1.49,0,.27,(174,179,116))]:
        planter.profile((x,y,z), [(0,.55*r),(.26,r),(.48,.21*r)], 6, c, closed=False)
    planter.save('planter')

    lantern = Mesh()
    lantern.profile((0,0,0), [(0,.20),(.08,.26),(.17,.18),(.55,.17),(.61,.27),(.77,.03)],
                     6, dark, closed=False)
    # Lamp faces extend beyond the iron core, leaving the corner silhouettes dark.
    lantern.profile((0,0,0), [(.20,.196),(.52,.196)], 6, (255,222,141), closed=False)
    lantern.save('lantern')

    sky = Mesh()
    bands = [(-12,(235,165,124)),(-2,(245,175,131)),(4,(229,139,112)),
             (10,(177,110,125)),(19,(112,107,146)),(28,(88,99,137))]
    for (y,c), (h,d) in zip(bands,bands[1:]):
        for i in range(16):
            a,b = i*TAU/16, (i+1)*TAU/16
            pts = [(27*math.cos(t), height, 27*math.sin(t)) for t,height in [(a,y),(b,y),(b,h),(a,h)]]
            sky.face(pts, [(0,0)]*4, c, colors=[c,c,d,d])
    sky.save('sunset')
    disc = Mesh()
    disc.face([(2*math.cos(t*TAU/20),2*math.sin(t*TAU/20),0) for t in range(20)],
              [(0,0)]*20, (255,237,172), (0,0,1))
    disc.save('sun_disc')


def quaternion(x=0, y=0, z=0):
    a,b,c = (math.radians(v)/2 for v in (x,y,z))
    sx,sy,sz = map(math.sin, (a,b,c))
    cx,cy,cz = map(math.cos, (a,b,c))
    return (sx*cy*cz-cx*sy*sz, cx*sy*cz+sx*cy*sz, cx*cy*sz-sx*sy*cz, cx*cy*cz+sx*sy*sz)


def actor(enemy):
    name = 'sentinel' if enemy else 'keeper'
    h, arm, leg = (0.56,.40,.23) if enemy else (.69,.33,.15)
    shoulders = .54 if enemy else .51
    spine, elbow, knee, ankle = .30, .275, h/2, .146
    shoulder = shoulders - spine
    skeleton = [(None,(0,h,0)), (BASE,(0,0,0)), (CHEST,(0,spine,0)),
                (RIBS,(arm,shoulder,0)), (RIBS,(-arm,shoulder,0)),
                # Slightly behind the arm's axis, which tells the ragdoll which way an elbow folds.
                (R_ARM,(0,-elbow,.03)), (L_ARM,(0,-elbow,.03)),
                (BASE,(leg,0,0)), (BASE,(-leg,0,0)), (R_LEG,(0,knee-h,0)), (L_LEG,(0,knee-h,0)),
                (R_SHIN,(0,ankle-knee,0)), (L_SHIN,(0,ankle-knee,0)),
                (RIBS,(0,shoulder+.11,-.01)), (RIBS,(0,shoulder,.15))]
    bones = []
    for bone,(parent,offset) in zip(BONES,skeleton):
        row = {'name':bone, 'rest':[*(round(v,6) for v in offset),0,0,0,1,1,1,1]}
        if parent is not None:
            row['parent'] = parent
        bones.append(row)
    descriptor(asset('rig', name, 'skel.json'), {'version':1, 'bones':bones})

    m = Mesh(True)
    chest, accent, trim, pants, mask = ((89,125,111),(206,106,82),(243,177,106),(105,76,87),(160,189,159)) if enemy else \
        ((116,62,85),(233,119,70),(242,195,124),(62,90,111),(229,175,126))
    # (height, half width, half depth, forward/back shift, tint); limbs, cuffs, boots and
    # trims share tapered shells instead of layering several closed meshes on each joint.
    m.actor_shell((0,h,0), [(-.08,.24,.15,0,chest),(-.025,.29,.19,0,trim),
                            (.055,.30,.195,0,trim),(.12,.29,.192,0,chest),
                            (.43,.35 if enemy else .29,.23,0,chest),
                            (.50,.25,.178,0,accent),(.575,.21,.157,0,accent)],
                  6,RIBS,joints=[(.43,CHEST)],blend_hips=True)
    uv = [(0,0),(1,0),(1,1),(0,1)]
    m.face([(-.085,h+.15,-.213),(.085,h+.15,-.213),(.086,h+.39,-.242),(-.086,h+.39,-.242)],
           uv,accent,(0,0,-1),CHEST)
    m.face([(0,h+.276,-.25),(.042,h+.34,-.25),(0,h+.414,-.25),(-.042,h+.34,-.25)],
           uv,trim,(0,0,-1),CHEST)
    # The thigh's radii halfway down, so the knee has a ring to bend without changing the outline.
    at_knee = (knee-.184)/(h+.024-.184)
    knee_ring = (knee,.088+.027*at_knee,.087+.019*at_knee,-.018*(1-at_knee),pants)
    for side, upper, forearm, thigh, shin, foot in [(1,R_ARM,R_FOREARM,R_LEG,R_SHIN,R_FOOT),
                                                    (-1,L_ARM,L_FOREARM,L_LEG,L_SHIN,L_FOOT)]:
        sleeve = accent if enemy else chest
        m.actor_shell((side*arm,h+shoulders,0), [(-.58,.065,.067,-.007,mask),
                      (-.48,.082,.080,-.016,mask),(-.435,.11,.11,-.017,trim),
                      (-.329,.108,.105,0,trim),(-elbow,.096,.088,0,sleeve),(.08,.119,.110,0,sleeve)],
                      5,upper,joints=[(-elbow,forearm)])
        boot = accent if enemy else pants
        m.actor_shell((side*leg,0,0), [(0,.087,.157,-.053,boot),(.102,.104,.167,-.055,boot),
                      (ankle,.11,.128,-.044,trim),(.184,.088,.087,-.018,pants),
                      knee_ring,(h+.024,.115,.106,0,pants)],5,thigh,joints=[(knee,shin),(ankle,foot)])
    head = h + shoulders + .11
    crown = [(.28,.225,.188,0,mask),(.39,.14,.133,0,trim)] if enemy else [
             (.226,.221,.192,0,mask),(.268,.232,.203,-.019,trim),
             (.31,.219,.190,0,pants),(.42,.096,.086,0,pants)]
    m.actor_shell((0,head,-.01), [(-.04,.13,.114,0,mask),(.055,.21,.186,0,mask),*crown],8,HEAD)
    for side in (-1,1):
        for y_half,x_half,z,color in [(.035,.041,-.204,(48,49,65)),
                                      (.018,.016,-.207,(255,221,142) if enemy else (226,240,222))]:
            mid = side*.084
            pts = [(mid+x*x_half,head+.176+y*y_half,z) for x,y in [(-1,-1),(1,-1),(1,1),(-1,1)]]
            m.face(pts,uv,color,(0,0,-1),HEAD)
    if enemy:
        for side in (-1,1):
            m.actor_shell((side*.14,head+.24,-.007), [(0,.09,.082,0,trim),
                          (.19,.076,.068,0,accent),(.36,.019,.016,0,accent)],4,HEAD)
    else:
        grip = h+shoulders-.51
        # The ochre baton has one hooked profile and follows the right forearm.
        brass = (255,218,156)
        m.actor_shell((arm,grip,-.023), [(-.55,.043,.081,-.10,trim),
                      (-.45,.055,.103,-.081,brass),(-.40,.052,.054,-.031,brass),
                      (-.21,.055,.048,0,brass),(-.18,.081,.065,0,trim),
                      (-.13,.084,.067,0,trim),(-.10,.038,.036,0,pants),
                      (.045,.034,.033,0,pants)],4,R_FOREARM)
    m.actor_shell((0,h+shoulders,.15), [(-.38,.103,.045,.02,trim),
                   (-.28,.144,.052,.028,accent),(-.055,.168,.075,0,accent),
                   (.02,.161,.077,0,accent)],5,MANTLE)
    m.save(name)

    clips = []
    def clip(label, duration, poses):
        tracks = []
        for bone in range(len(BONES)):
            if not any(bone in pose for _,pose in poses):
                continue
            keys = []
            for t, pose in poses:
                x,y,z,dy = (*pose.get(bone, (0,0,0)), 0)[:4]
                px,py,pz = skeleton[bone][1]
                keys.append([round(t*duration,6),round(px,6),round(py+dy,6),round(pz,6),
                             *(round(v,8) for v in quaternion(x,y,z)),1,1,1])
            tracks.append({'bone':bone, 'keys':keys})
        clips.append({'name':label, 'duration':duration, 'tracks':tracks})

    idle = {R_ARM:(13,0,10),L_ARM:(10,0,-13),MANTLE:(-12,9,0)} if not enemy else {R_ARM:(25,0,17),L_ARM:(22,0,-17),HEAD:(3,-9,0)}
    idle_peak = idle.copy()
    idle_peak.update({BASE:(0,0,0,.035), CHEST:(2,1,-1), HEAD:(-3,7,3), MANTLE:(-24,-10,-6)})
    clip('idle', 1.50 if enemy else 1.16, [(0,idle),(.5,idle_peak),(1,idle)])
    step_a = {BASE:(0,0,0,-.038), CHEST:(9,9,3), R_ARM:(-16,0,11), L_ARM:(39,0,-11),R_LEG:(34,0,0),L_LEG:(-18,0,0),MANTLE:(-29,3,-7)}
    step_b = {BASE:(0,0,0,-.038), CHEST:(9,-9,-3), R_ARM:(41,0,11), L_ARM:(-19,0,-11),R_LEG:(-18,0,0),L_LEG:(34,0,0),MANTLE:(-29,-3,7)}
    mid = {CHEST:(7,0,0), R_ARM:(14,0,10), L_ARM:(12,0,-10),MANTLE:(-39,0,0)}
    clip('stride', .78 if enemy else .52, [(0,step_a),(.25,mid),(.5,step_b),(.75,mid),(1,step_a)])
    if enemy:
        prep = {BASE:(0,0,0,-.075),CHEST:(-15,-22,-9),R_ARM:(147,0,35),L_ARM:(117,0,-42),HEAD:(-16,6,2),MANTLE:(-37,0,0)}
        hit = {BASE:(0,0,0,-.065),CHEST:(24,7,0),R_ARM:(68,-18,4),L_ARM:(65,12,-4),R_LEG:(19,0,0),L_LEG:(-18,0,0),HEAD:(2,0,0)}
        clip('pounce', 1.08, [(0,idle),(.39,prep),(.48,prep),(.56,hit),(.71,hit),(1,idle)])
    else:
        strikes = [
          ('sweep', .38, {CHEST:(-7,35,-8),R_ARM:(32,-60,92),L_ARM:(24,0,-24),MANTLE:(-26,32,14)},
                         {CHEST:(12,-46,8),R_ARM:(88,20,-28),L_ARM:(-8,0,-32),R_LEG:(20,0,0),MANTLE:(-20,-35,-16)}),
          ('return', .41, {CHEST:(4,-44,8),R_ARM:(71,25,-36),L_ARM:(18,0,-21),MANTLE:(-25,-36,-13)},
                          {CHEST:(11,53,-7),R_ARM:(69,-12,77),L_ARM:(-13,0,-33),L_LEG:(20,0,0),MANTLE:(-23,28,12)}),
          ('crown', .62, {BASE:(0,0,0,-.07),CHEST:(-18,14,-4),R_ARM:(157,0,35),L_ARM:(78,0,-32),MANTLE:(-42,0,-8)},
                         {BASE:(0,0,0,-.09),CHEST:(28,-11,0),R_ARM:(82,0,2),L_ARM:(61,0,-26),R_LEG:(26,0,0),L_LEG:(-16,0,0),MANTLE:(-36,0,11)}),
        ]
        for label, duration, prep, hit in strikes:
            clip(label,duration,[(0,idle),(.28,prep),(.49,hit),(.68,hit),(1,idle)])
    clip('stagger', .26, [(0,idle),(.21,{BASE:(0,0,0,-.04),CHEST:(-26,9,12),R_ARM:(-22,0,33),L_ARM:(-18,0,-43),HEAD:(-19,0,0)}),(1,idle)])
    down = {BASE:(0,0,0,-.11), CHEST:(-77,0,21), R_ARM:(-13,0,37), L_ARM:(32,0,-18), R_LEG:(-36,0,0),L_LEG:(-41,0,0),MANTLE:(-28,0,0)}
    clip('down', .56, [(0,idle),(.35,{BASE:(0,0,0,-.11),CHEST:(-28,10,12),R_LEG:(-28,0,0),L_LEG:(-28,0,0)}),(1,down)])
    descriptor(asset('rig',name,'anim3d.json'), {'version':1, 'clips':clips})


def audio(name, seconds, sample):
    data = io.BytesIO()
    count = round(seconds*22050)
    with wave.open(data, 'wb') as out:
        out.setparams((1,2,22050,count,'NONE','not compressed'))
        out.writeframes(b''.join(struct.pack('<h', int(32767*max(-1,min(1,sample(i/count))))) for i in range(count)))
    FILES[asset('audio',name,'wav')] = data.getvalue()


def sounds():
    # A periodic noise-like sum and a few short resonant chimes; all synthesized here.
    modes = [(83 + i*31 + i*i*7, (i*i*13 % 97)/97) for i in range(26)]
    audio('fountain', 2, lambda t: .105*(.82+.18*math.sin(TAU*5*t))*sum(math.sin(TAU*(n*t+p)) for n,p in modes)/8)
    audio('swing', .22, lambda t: .36*math.sin(math.pi*t)**2 *
          (math.sin(TAU*(130*t-52*t*t))+.4*math.sin(TAU*(197*t-81*t*t))))
    audio('impact', .23, lambda t: .66*min(t*35,1)*math.exp(-7*t)*
          (math.sin(TAU*(78*t-22*t*t))+.32*math.sin(TAU*151*t)))
    audio('clear', .58, lambda t: .24*sum(min(max(0,(t-d)*42),1)*math.exp(-9*max(0,t-d))*
          math.sin(TAU*f*(t-d)) for d,f in [(0,254),(.17,319),(.34,381)]))


def verify_references():
    def need(condition, reason):
        if not condition:
            raise ValueError(reason)

    manifest = json.loads((ROOT/'blit-project.json').read_text(encoding='utf-8'))
    types = json.loads((ROOT/manifest['registry']).read_text(encoding='utf-8'))['components']
    entities = {}
    links = []
    current = None
    path_keys = {'mesh','material','texture','clip','skeleton','animations'}
    scene = (ROOT/manifest['scene']).read_text(encoding='utf-8').splitlines()
    need(scene[0].startswith('scene 1 '), 'Scene requires its format header')
    for line in scene[1:]:
        words = shlex.split(line, comments=True)
        if not words:
            continue
        label, *fields = words
        if label == 'entity':
            current, = fields
            need(current not in entities, f'Duplicate entity: {current}')
            entities[current] = {}
            continue
        need(current is not None and label in types, f'Unknown component: {label}')
        attrs = dict(f.split('=',1) for f in fields)
        need(len(attrs) == len(fields) and label not in entities[current], f'Duplicate fields/component: {current}.{label}')
        entities[current][label] = attrs
        for field,value in attrs.items():
            need(field in types[label], f'Unknown field: {label}.{field}')
            typ = types[label][field]
            if typ == 'entity':
                need(value.startswith('@'), f'Bad entity reference: {value}')
                links.append(value[1:])
            elif typ == 'path' and field in path_keys:
                need(value in FILES, f'Missing generated asset: {value}')
            elif typ == 'float':
                need(math.isfinite(float(value)), f'Invalid float: {value}')
            elif typ == 'uint32':
                need(0 <= int(value) <= 2**32-1, f'Invalid unsigned integer: {value}')
            elif typ == 'bool':
                need(value in ('true','false'), f'Invalid boolean: {value}')
    for link in links:
        need(link in entities, f'Missing scene entity: {link}')
    for name, data in FILES.items():
        if name.endswith('.mesh.json'):
            mesh = json.loads(data)
            v = mesh['vertices']
            need(len(v) == len(mesh['colors']) and all(len(row) == 8 for row in v), f'Bad vertex rows: {name}')
            for primitive in mesh['primitives']:
                indices = primitive['indices']
                need(len(indices) % 3 == 0 and max(indices) < len(v), f'Bad indices: {name}')
                for a,b,c in zip(indices[::3],indices[1::3],indices[2::3]):
                    n = cross(sub(v[b][:3],v[a][:3]),sub(v[c][:3],v[a][:3]))
                    need(sum(x*y for x,y in zip(n,v[a][3:6])) > 0, f'Degenerate or inverted face: {name}')
        if name.endswith('.material.json'):
            image = json.loads(data).get('texture')
            need(image is None or image in FILES, f'Missing material texture: {name}')
    skin_costs = {}
    for name, comps in entities.items():
        if 'Animator3D' not in comps:
            continue
        row = comps['Animator3D']
        bones = json.loads(FILES[row['skeleton']])['bones']
        clips = json.loads(FILES[row['animations']])['clips']
        mesh = json.loads(FILES[comps['MeshRenderer3D']['mesh']])
        need(all(-1 <= b.get('parent',-1) < i for i,b in enumerate(bones)), f'Unordered bones: {name}')
        need(len(mesh['skin']) == len(mesh['vertices']) and
             all(max(a,b) < len(bones) and u+v == 255 for a,u,b,v in mesh['skin']), f'Bad skin rows: {name}')
        need(any(0 < row[1] < 255 for row in mesh['skin']), f'No blended skin weights: {name}')
        # Match Scene3D's runtime allocation, which gathers unique indices per primitive.
        skin_costs[name] = sum(len(set(p['indices'])) for p in mesh['primitives'])
        need(row['clip'] in {clip['name'] for clip in clips}, f'Missing initial clip: {name}')
        for clip in clips:
            for track in clip['tracks']:
                times = [k[0] for k in track['keys']]
                need(track['bone'] < len(bones) and times == sorted(set(times)) and
                     times[0] == 0 and times[-1] == clip['duration'], f'Bad key times: {name}.{clip["name"]}')
    need(sum(skin_costs.values()) <= SKIN_VERTEX_BUDGET, f'Skin budget exceeded: {skin_costs}')
    print(f'Validated {len(entities)} scene entities, {len(links)} entity reference(s), and {len(FILES)} generated assets.')
    print(f'Skinned vertices: {skin_costs}, total {sum(skin_costs.values())}/{SKIN_VERTEX_BUDGET}.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true', help='Validate scene references and compare generated bytes without writing.')
    args = parser.parse_args()
    images()
    courtyard()
    actor(False)
    actor(True)
    sounds()
    verify_references()
    for name, data in FILES.items():
        path = ROOT/name
        if args.check:
            if not path.is_file() or path.read_bytes() != data:
                parser.error(f'{name} is missing or stale; rerun {Path(__file__).name} without --check')
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
    print('Generated bytes match.' if args.check else f'Wrote {len(FILES)} assets.')


if __name__ == '__main__':
    main()
