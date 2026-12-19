"""Read the prints without altering them. Emit closed, textured UE procedural meshes for all 3 standee variants."""
from collections import Counter
from pathlib import Path
import struct

import cv2
import mapbox_earcut
import numpy as np
from shapely.geometry import Polygon, Point, LineString
from shapely.geometry.polygon import orient

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets"
HEIGHT = 175.0


def outline(print_path: Path, rim: float, simplify_eps: float, extra_checks=None):
    bgr = cv2.imdecode(np.fromfile(print_path, np.uint8), cv2.IMREAD_COLOR)
    assert bgr is not None, f"Failed to load {print_path}"
    h, w = bgr.shape[:2]
    # Only the silhouette determines the die line. No red-removal zone or floor plane.
    contours, _ = cv2.findContours((bgr.min(axis=2) < 224).astype(np.uint8),
                                   cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_NONE)
    edge = max(contours, key=cv2.contourArea).reshape(-1, 2).astype(float) + 0.5
    # Smooth dense, pixel-spaced coordinates before simplification to avoid
    # smoothing from the ankle all the way to the tip of a long flat foot.
    for _ in range(5):
        edge = (np.roll(edge, -1, 0) + 2 * edge + np.roll(edge, 1, 0)) * 0.25
    silhouette = Polygon(edge).buffer(0)
    cut = orient(silhouette.buffer(rim, quad_segs=12).simplify(simplify_eps), sign=1.0)
    assert cut.is_valid and not cut.interiors and cut.contains(silhouette), f"Invalid die line for {print_path.name}"
    x0, y0, x1, y1 = cut.bounds
    assert min(x0, y0, w - x1, h - y1) > 0.5, f"UV margin clipped for {print_path.name}"
    if extra_checks is not None:
        extra_checks(cut, w, h)
    print(f"[{print_path.name}] Print {w} x {h}, die line {tuple(round(v, 1) for v in cut.bounds)}, white edge {rim} px")
    return np.asarray(cut.exterior.coords[:-1]), np.array([w, h])


def make_board(raw, size):
    n = len(raw)
    uv = raw / size
    span = np.ptp(raw, axis=0)
    yz = (raw.max(axis=0) - [span[0] / 2, 0] - raw) * (HEIGHT / span[1])
    faces = mapbox_earcut.triangulate_float64(yz, np.array([n], np.uint32)).reshape(-1, 3)
    assert len(faces) == n - 2
    # UE GenerateBoxMesh: the top quad is (-,+), (+,+), (+,-), (-,-)
    # with indices (0,1,3), (1,2,3). Cross(B-A,C-A) points inward.
    white = (0.03, 0.03)
    verts = [(1, *p, 1, 0, 0, *t) for p, t in zip(yz, uv)]
    verts += [(-1, *p, -1, 0, 0, *white) for p in yz]
    triangles = list(faces[:, [0, 2, 1]]) + list(faces + n)
    for a, b in zip(yz, np.roll(yz, -1, axis=0)):
        dy, dz = (b - a) / np.linalg.norm(b - a)
        k = len(verts)
        for x, p in [(1, a), (-1, a), (-1, b), (1, b)]:
            verts.append((x, *p, 0, dz, -dy, *white))
        triangles.extend([(k, k + 2, k + 1), (k, k + 3, k + 2)])
    return np.array(verts, dtype="<f4"), np.array(triangles, dtype="<i4")


def verify(label: str, verts, tris):
    n = len(verts) // 6
    assert len(verts) == 6 * n and len(tris) == 4 * n - 4
    assert np.isfinite(verts).all() and 0 <= tris.min() and tris.max() < len(verts)
    assert np.all((verts[:, 6:] > 0) & (verts[:, 6:] < 1))
    xyz = verts[:, :3].astype(float)
    assert xyz[:, 2].min() == 0 and xyz[:, 2].max() == HEIGHT
    a, b, c = xyz[tris].transpose(1, 0, 2)
    signed = np.einsum("ij,ij->i", np.cross(c - a, b - a), verts[tris[:, 0], 3:6])
    assert (signed > 1e-7).all(), f"[{label}] Reversed or degenerate triangles"
    assert np.isclose(signed[:n - 2].sum() / 2, Polygon(xyz[:n, 1:]).area)
    # Weld UV and hard-normal seams for a manifold check.
    _, welded = np.unique(xyz, axis=0, return_inverse=True)
    edges = Counter()
    for i, j, k in welded.reshape(-1)[tris]:
        edges.update([(i, j), (j, k), (k, i)])
    assert all(count == 1 and edges[b, a] == 1 for (a, b), count in edges.items()), f"[{label}] Non-manifold edge"
    print(f"  -> {label}: {n} contour points, {len(verts)} vertices, {len(tris)} triangles, "
          f"{np.ptp(xyz[:, 1]):.2f} x {HEIGHT:.2f} x 2 cm, watertight")


def check_v0(cut, w, h):
    # Negative space at the ankles and beneath the far foot must open to the outside.
    assert cut.disjoint(LineString([(494, 1145), (500, 1260), (530, 1410),
                                    (489, 1444), (300, 1470), (300, 1535)]))
    for xy in [(126, 657), (195, 580), (205, 1416), (468, 1395), (523, 1485), (696, 1463)]:
        assert cut.contains(Point(xy)), f"Missing print at {xy}"


def check_legs_open(cut, w, h):
    # Centerline between legs at bottom must open to exterior (feet clearly separated!)
    cx = (cut.bounds[0] + cut.bounds[2]) * 0.5
    assert cut.disjoint(LineString([(cx, cut.bounds[3] - 35), (cx, h - 1)])), "Feet gap closed!"


VARIANTS = [
    ("standee_print.png",   "standee_mesh.bin",   8.5, 0.68, check_v0),
    ("standee_print_1.png", "standee_mesh_1.bin", 7.2, 0.68, check_legs_open),
    ("standee_print_2.png", "standee_mesh_2.bin", 8.2, 0.68, check_legs_open),
]


if __name__ == "__main__":
    for print_name, mesh_name, rim, eps, checks in VARIANTS:
        raw, size = outline(ASSETS / print_name, rim, eps, checks)
        v, t = make_board(raw, size)
        verify(mesh_name, v, t)
        (ASSETS / mesh_name).write_bytes(
            struct.pack("<II", len(v), t.size) + v.tobytes() + t.tobytes())
