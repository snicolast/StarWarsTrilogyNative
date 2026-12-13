"""Star Wars Trilogy as NicoEngine's Model 3 tools read it (the engine's
tools/model3/game.py says what each name means): its ROM's chips and how
they interleave, and its hooks. Where its program is (Step 2.1: an 8 MB CROM,
the boot code copies its first 2 MB to RAM 0 and jumps to 0x100) is what the
tools take when nothing is said.

build.bat, build_linux.sh, build_mac.sh and NicoLauncher run
tools/romtool.py, analyze.py and recomp.py, which run the engine's
(tools/nico_tools.py) with this file. What the hooks call is the runtime's:
src/runtime/game_hooks.h and aim_hooks.cpp."""

NAME = "Star Wars Trilogy"
SET = "swtrilgy"
SET_LABEL = "swtrilgy.zip (Rev. A)"

# (chip, crc32, offset) per region, interleaved as stride/chunk/byte_swap say.
# dsb_* is the Digital Sound Board 2 (68000 + MPEG music and voices);
# drive_program the Z80 of the force feedback board. src/runtime/rom_zip.cpp
# has the same table, for the game reading the zip (tests/rom_table_test.py
# checks it).
REGIONS = {
    "crom": dict(stride=8, chunk=2, swap=True, files=[
        ("epr-21382a.20", 0x69BAF117, 0x0000000),
        ("epr-21381a.19", 0x2DD34E28, 0x0000002),
        ("epr-21380a.18", 0x780FB4E7, 0x0000004),
        ("epr-21379a.17", 0x24DC1555, 0x0000006)]),
    "banked_crom": dict(stride=8, chunk=2, swap=True, files=[
        ("mpr-21342.04", 0x339525CE, 0x0000000),
        ("mpr-21341.03", 0xB2A269E4, 0x0000002),
        ("mpr-21340.02", 0xAD36040E, 0x0000004),
        ("mpr-21339.01", 0xC0CE5037, 0x0000006),
        ("mpr-21346.08", 0xC8733594, 0x1000000),
        ("mpr-21345.07", 0x6C183A21, 0x1000002),
        ("mpr-21344.06", 0x87453D76, 0x1000004),
        ("mpr-21343.05", 0x12552D07, 0x1000006),
        ("mpr-21350.12", 0x486195E7, 0x2000000),
        ("mpr-21349.11", 0x3D39454B, 0x2000002),
        ("mpr-21348.10", 0x1F7CC5F5, 0x2000004),
        ("mpr-21347.09", 0xECB6B934, 0x2000006)]),
    "vrom": dict(stride=32, chunk=2, swap=False, files=[
        ("mpr-21359.26", 0x34EF4122, 0x0000000),
        ("mpr-21360.27", 0x2882B95E, 0x0000002),
        ("mpr-21361.28", 0x9B61C3C1, 0x0000004),
        ("mpr-21362.29", 0x01A92169, 0x0000006),
        ("mpr-21363.30", 0xE7D18FED, 0x0000008),
        ("mpr-21364.31", 0xCB6A5468, 0x000000A),
        ("mpr-21365.32", 0xAD5449D8, 0x000000C),
        ("mpr-21366.33", 0xDEFB6B95, 0x000000E),
        ("mpr-21367.34", 0xDFD51029, 0x0000010),
        ("mpr-21368.35", 0xAE90FD21, 0x0000012),
        ("mpr-21369.36", 0xBF17EEB4, 0x0000014),
        ("mpr-21370.37", 0x2321592A, 0x0000016),
        ("mpr-21371.38", 0xA68782FD, 0x0000018),
        ("mpr-21372.39", 0xFC3F4E8B, 0x000001A),
        ("mpr-21373.40", 0xB76AD261, 0x000001C),
        ("mpr-21374.41", 0xAE6C4D28, 0x000001E)]),
    "sound_program": dict(stride=1, chunk=1, swap=True, files=[
        ("epr-21383.21", 0x544D1E28, 0x0000000)]),
    "sound_samples": dict(stride=1, chunk=1, swap=True, files=[
        ("mpr-21355.22", 0xC1B2D326, 0x0000000),
        ("mpr-21357.24", 0x02703FAB, 0x0400000)]),
    "dsb_program": dict(stride=1, chunk=1, swap=True, files=[
        ("epr-21384.2", 0x12FA4780, 0x0000000)]),
    "dsb_mpeg": dict(stride=1, chunk=1, swap=False, files=[
        ("mpr-21375.18", 0x735157A9, 0x0000000),
        ("mpr-21376.20", 0xE635F81E, 0x0400000),
        ("mpr-21377.22", 0x720621F8, 0x0800000),
        ("mpr-21378.24", 0x1FCF715E, 0x0C00000)]),
    "drive_program": dict(stride=1, chunk=1, swap=False, files=[
        ("epr-21119.ic8", 0x65082B14, 0x0000000)]),
}

# Chip -> what it is, for the error when a set lacks it
NOTES = {
    "epr-21119.ic8": "force feedback board of the joystick; without it the game stops at "
                     "FAILED FEEDBACK LEVER INITIALIZE. Older swtrilgy sets do not have it",
}

# Other Star Wars Trilogy sets that MAME knows, by the CRC of their CROM
# chips: they are a different program, so the port cannot use them. In a split
# set (MAME's default) a clone zip holds only its own chips, so none of the
# shared ones are there either.
OTHER_SETS = {
    "the original release (swtrilgya), not Rev. A": {0x61AD51D9, 0x49B182F2, 0xBB5757BF, 0x0B9C44A0},
    "the prototype (swtrilgyp), not Rev. A": {0x84734E94, 0xE4147534, 0x322B67A5, 0xDA7D49FA},
}

# The vblank wait loops are not hooked yet: none found so far
IDLE_LOOPS = set()

AFTER = {
    # The mullis that turn the lever into the sight's yaw (x * 28) and pitch
    # (y * 21) in fn_0007C894 (0x10000 = 360 degrees): the runtime adds the
    # lever's precision between steps and widens the yaw so the sight reaches
    # the sides of a widescreen view (rt_aim_angle)
    0x0007C8C8: lambda i: f"c.r[{i.d}] = rt_aim_angle(0, c.r[{i.d}]);",
    0x0007C8BC: lambda i: f"c.r[{i.d}] = rt_aim_angle(1, c.r[{i.d}]);",
    # On foot and on the speeders (Hoth, Endor) the sight is a position, not
    # an angle: fn_00053F78 multiplies the lever (copied to 0x2260E0/E2) by
    # 0.647 (x) and 0.490 (y); the runtime widens x and adds the lever's
    # precision (rt_ground_aim)
    0x00053FB4: lambda i: f"c.f[{i.d}].d = rt_ground_aim(0, c.f[{i.d}].d);",
    0x00053FEC: lambda i: f"c.f[{i.d}].d = rt_ground_aim(1, c.f[{i.d}].d);",
    # In Hoth's base (the tunnels and the hangar, on foot) fn_000E2998 places
    # the sight itself: the lever's signed bytes (0x22153C/D) times 244.8 / 128
    # (x, negated) and 188.8 / 128 (y), from 0x23B618 +0x4C / +0x50, at 128
    # units ahead; the multiplier is the instruction's frC. Widened and made
    # finer as on the snow (rt_base_aim)
    0x000E2A3C: lambda i: f"c.f[{i.d}].d = rt_base_aim(0, c.f[{i.d}].d, c.f[{i.c}].d);",
    0x000E2A38: lambda i: f"c.f[{i.d}].d = rt_base_aim(1, c.f[{i.d}].d, c.f[{i.c}].d);",
}
