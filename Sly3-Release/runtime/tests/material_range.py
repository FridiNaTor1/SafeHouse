"""Distance and fade checks shared by the GL material tests."""
import numpy as np


def verify_range(draw):
    # A horizontal ramp with a constant half-height tile. The same ramp in
    # the lower-right quadrant exercises the second palette contribution.
    atlas = np.empty((128, 128, 4), dtype="u1")
    atlas[:64, :64] = (48, 96, 128, 255)
    atlas[:64, :64, 0] = np.arange(64) * 3 + 32
    atlas[:64, 64:] = (128, 128, 255, 128)
    atlas[64:, :64] = (128, 190, 0, 255)
    atlas[64:, 64:] = atlas[:64, :64]
    stats = {}
    for kind in ("single", "refined", "paired", "paired-add"):
        paired = kind.startswith("paired")
        added = int(kind == "paired-add")
        color = (0, 0, 0, -1) if paired else (1, 1, 1, 1)
        if kind == "refined":
            color = (-2, 1023 / 1024, 0, 1)

        def image(cm=0, fade=25, height=.046875, pbr=0):
            # Test a point 750 cm from the eye. Both adapters draw a 2 cm
            # quad with a front-facing normal and exactly the same UV grid.
            flags = 1 | ((cm // 50 | fade << 8) << 17 if cm and height else 0)
            layout = (1/128, 1/128, -4 * (pbr + 1) - 1, 1/128)
            params = (0, .7, 0, -3 if paired else 0)
            return draw(atlas, color, layout, params, (450, 0, 600), height, added, flags)

        full = image()
        flat = image(height=0)
        middle = image(1000, 50)
        # A nearby surface, an out-of-range surface and a midpoint have
        # independent expected results. Ignore UV wrap in the edge columns.
        assert np.array_equal(full, image(8000, 5)), kind
        assert np.array_equal(full, image(1000, 10)), kind
        assert np.array_equal(flat, image(200, 100)), kind
        assert np.array_equal(flat, image(200, 5)), kind
        assert np.array_equal(full[:, :, 3], middle[:, :, 3]), kind
        assert np.array_equal(full[:, :, 3], flat[:, :, 3]), kind
        crop = np.s_[:, 24:-24, 0]
        diff = lambda frame: np.abs(frame[crop].astype(float) - flat[crop]).mean()
        error = diff(full)
        assert error > .5 and .2 < diff(middle) / error < .8, (kind, error, diff(middle))
        # Height has no effect past the limit. The authored PBR term survives.
        lit = image(200, 100, pbr=100)
        assert np.array_equal(lit, image(height=0, pbr=100)), kind
        assert not np.array_equal(lit, flat), kind
        stats[kind] = {"displacement": float(error), "half": float(diff(middle) / error)}
    return stats
