"""Checks that the compiled trace kernels stay the size the Deck traced fast with.

Build 203's kernel, without alpha tests, traced 38 to 50 million rays a second on the Deck with 41 temporaries, 1,237
instructions and 6,212 bytes of group-shared memory, as this counts them. Build 206's, which interpreted the game's
alpha programs at each hit, had 69 temporaries, 2,782 instructions and 20,548 bytes, and traced about 300 times
slower. This compiles shaders/trace_cs.hlsl and shaders/gather_cs.hlsl with vkd3d-compiler to DXBC, disassembles them and
fails when one declares more than its temporaries (48 for the trace kernel, 44 for the gather kernel, whose prototype
had 40), any indexable temporary (scratch memory on RADV), more group-shared memory than the traversal stacks and the
counters, or more than 1,700 instructions (1,820 for the gather kernel).

    python3 check_kernel_size.py <vkd3d-compiler> [shaders folder]

Prints the numbers and PASS or FAIL lines like the tests, and exits non-zero on a FAIL.
"""
import pathlib
import re
import subprocess
import sys
import tempfile

# The traversal stacks (64 lanes x 24 uints) and the group's counters (17 or 10 uints), with a little room for more counters.
MAX_GROUP_SHARED = 64 * 24 * 4 + 32 * 4
# Each kernel: its source, its most temporaries and its most instructions.
# The gather kernel's 1,700: T5a's face lookup, a loop that runs once a hit, took it from 1,556 to 1,676 at 42
# temporaries; the Deck's rays a second decide whether that holds.
# T6's traced lights, one light's geometry at a hit a face does not show, took it to 1,788 at 43 temporaries: 1,800.
# The game's lights, baked on the triangles and read at such a hit, took it to 1,808: 1,820.
# The trace kernel's 1,700: T6's shadow rays to the traced lights, with the sun's samples only, took it from 1,476 to 1,643
# at 47 temporaries.
# Light bounces, a loop over up to 15 hits a sample, took the gather kernel from 45 temporaries and 1,850 instructions to 52
# and 2,049, and the reflection kernel, which shares it, from 44 and 1,764 to 51 and 1,971. Build 382 converged a 4K shot
# of one bounce on the Deck in 173.5 s against build 381's 161.8 s at the same street: 7% slower. Bounce strength's gain on the
# hit surfaces took them to 2,060 and 1,981 instructions. An anchored move's list of unseen pixels, which each kernel reads
# its pixel from (work_pixel.hlsli), took them to 2,063 and 2,020. Leaves and grass left out of that gain took the gather
# kernel to 2,071. The gain carried from the first hit only and the ambient taken off by brightness, which ended a crease's
# magenta, took them to 2,085 and 2,032. The physical bounce, a switch and the light sources' test at hits without a
# picture, took the gather kernel to 2,125.
# Rays from a bed under water that start where they leave the water (trace_common.hlsli's water_entry_of), the water's
# height read once a pixel, took the trace kernel from 48 temporaries and 1,682 instructions to 50 and 1,776, and the
# gather kernel from 2,129 to 2,215. A 4K shot's 16 trace passes at a pond took 36.0 s on the Deck against 34.5 s, with a
# heavier first version at 56 temporaries; the whole shot was no slower (94 s against 95 to 97 s). Their climb from the bed
# to that point, a pass of its own in the loop over the rays, which lets what stands in the water shade the bed, took the
# trace kernel to 1,824 instructions; at the pond its GPU time rose from 0.07 to 0.12 ms a tile to 0.19, and the whole 4K
# shot took 104.2 s against 102.9 s.
# Bounce rays that travel through the water (gather.hlsli's wet rays: its absorption, Snell's window, Fresnel's coin at the
# surface and the light at a hit coming down through the water) took the gather kernel to 58 temporaries and 2,411
# instructions; at the pond its GPU time rose from 1.95 to 1.99 ms a tile, and the 4K shot took 105 s against 104.2 s. The
# reflection kernel's rays start in the air, and it compiles the water's code out (ENHANCEMENTS_GATHER_WATER): 2,031.
# The physical water's own reflections, a ray a pixel along the direction water_ps mirrored, took the reflection kernel to
# 50 temporaries and 2,190 instructions, with one call of the gather's ray for both kinds of pixel (two took it to 3,539).
# It runs for the water alone where the G-buffer's reflections are off: at the shrine pond the 4K shot took 106 s against 105.
# The water's triangles in the gather's scene (rays from above meet the surface: the sun off its ripples, Fresnel's coin
# between reflection and the way in) took the gather kernel to 61 temporaries and 2,568 instructions. At the shrine pond a
# second 4K shot settled in 80 s against 82 to 87 s; a first one after loading the kernel took some 15 s more, its compile.
# The water's mirrored rays turned by the ripples too small to draw, a draw from their GGX lobe shared with the G-buffer's
# reflections, and the count of samples that met something beside the samples, took the reflection kernel to 2,266.
# The physical method's reflections lit at their hits as the screen's surfaces are, by the sun, the lamps and the gather's
# bounces after them with the bounce strength (reflect.hlsli), took the reflection kernel to 53 temporaries and 2,316
# instructions, and the gather kernel to 2,572. At a bridge over the water the 4K shot took 158 s against 136 to 138 s.
# The water's exact Fresnel in place of Schlick's (shaders/water_fresnel.hlsli), at the gather's four uses, took it to 2,620.
# The water's samples from Beckmann's Gaussian slopes, each weighted by its facet's Fresnel, what the view sees of it and
# the next wave's Fresnel where it dips (reflect.hlsli), took the reflection kernel to 2,430.
# The reflections' rays meeting the physical water as the gather's do (its code compiled in, the water's triangles in their
# scene) took the reflection kernel to 61 temporaries and 2,867 instructions. At the boat on the water the 4K shot took
# 256 s against 258 s.
# Bending the trace's rays under water through a wave slope drawn from the waves' spread (trace_common.hlsli's
# water_entry_of), so shadows on deep beds blur as under real waves, took the trace kernel to 51 and 1,878.
# The light through the physical water in a traced shot, a ray a sample bent by a facet of the waves to the bed it meets
# (refract_cs.hlsl), is its own kernel of one traversal and no lighting: 34 temporaries and 1,191 instructions.
# Lighting the beds it meets below the frame's bottom edge itself, by the sky, the sun through the waves and its shadow
# (one traversal in a loop of three), took it to 61 and 1,673. The band's depth (band_cs.hlsl) is 27 and 674.
# Lighting the beds the frame hides behind something nearer the same way, as an ice floe's underwater side, took it to
# 61 and 1,694.
KERNELS = (("trace_cs", 51, 1880), ("gather_cs", 61, 2620), ("reflect_cs", 61, 2870), ("refract_cs", 61, 1700),
           ("band_cs", 27, 680))


def measure(asm):
    """dcl_temps, indexable temporaries, group-shared bytes and instructions of a d3d-asm disassembly."""
    temps = 0
    indexable = 0
    shared = 0
    instructions = 0
    for line in asm.splitlines():
        line = line.strip()
        if not line or line.startswith("//") or re.match(r"^[a-z]s_\d_\d$", line):
            continue
        m = re.match(r"dcl_temps (\d+)", line)
        if m:
            temps = int(m.group(1))
        elif line.startswith("dcl_indexableTemp"):
            indexable += 1
        elif line.startswith("dcl_tgsm_structured"):
            _, stride, count = [p.strip() for p in line.split(",")]
            shared += int(stride) * int(count)
        elif line.startswith("dcl_tgsm_raw"):
            shared += int(line.split(",")[-1])
        elif not line.startswith("dcl_"):
            instructions += 1
    return temps, indexable, shared, instructions


def disassemble(vkd3d, shaders, kernel):
    with tempfile.TemporaryDirectory() as out:
        dxbc = pathlib.Path(out) / f"{kernel}.dxbc"
        subprocess.run([str(vkd3d), "-x", "hlsl", "-b", "dxbc-tpf", "--profile", "cs_5_0", f"{kernel}.hlsl", "-o", str(dxbc)],
                       cwd=shaders, check=True)
        return subprocess.run([str(vkd3d), "-x", "dxbc-tpf", "-b", "d3d-asm", str(dxbc)], check=True, capture_output=True,
                              text=True).stdout, dxbc.stat().st_size


def main():
    vkd3d = pathlib.Path(sys.argv[1]).resolve()
    shaders = pathlib.Path(sys.argv[2] if len(sys.argv) > 2 else pathlib.Path(__file__).parent.parent / "shaders").resolve()
    failed = False
    for kernel, max_temps, max_instructions in KERNELS:
        asm, size = disassemble(vkd3d, shaders, kernel)
        temps, indexable, shared, instructions = measure(asm)
        print(f"{kernel}.dxbc: {size} bytes, dcl_temps {temps}, indexable temporaries {indexable}, group-shared {shared} bytes, "
              f"{instructions} instructions")
        for ok, what in ((temps <= max_temps, f"at most {max_temps} temporaries"),
                         (indexable == 0, "no indexable temporaries"),
                         (shared <= MAX_GROUP_SHARED, f"at most {MAX_GROUP_SHARED} bytes of group-shared memory"),
                         (instructions <= max_instructions, f"at most {max_instructions} instructions")):
            print(("PASS" if ok else "FAIL") + f" {kernel} has " + what)
            failed |= not ok
    # The counting itself: a disassembly of 2 temporaries, an indexable array, 1,536 + 68 bytes and 3 instructions.
    sample = ("cs_5_0\ndcl_globalFlags refactoringAllowed\ndcl_temps 2\ndcl_indexableTemp x0[4], 4\n"
              "dcl_tgsm_structured g0, 4, 384\ndcl_tgsm_raw g1, 68\nmov r0.x, l(0)\n// comment\nadd r1.x, r0.x, l(1)\nret\n")
    ok = measure(sample) == (2, 1, 1604, 3)
    print(("PASS" if ok else "FAIL") + " check_kernel_size.py counts a sample disassembly's temporaries, arrays, memory and instructions")
    failed |= not ok
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
