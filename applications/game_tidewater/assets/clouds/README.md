# clouds/

`cloudshape64.raw` is the reference project's own baked 64^3 Perlin-Worley base shape, extracted
from `public/clouds/baseShape64.bin` of dgreenheck/tidewater (MIT, (c) 2026 DRG Software Solutions
LLC). That file is a gzip frame whose payload is `NZZ1` + a 16-byte header + RGBA8 mips of a 64^3
volume; mip 0 is this file, and it is exactly what the reference samples for the cloud top
dilation, so the deck matches instead of approximating.

`gen/tw_gen_cloud.h` still produces a stand-in when this file is absent (three octaves of gradient
noise in R/G/B), which is close in structure but not in data.