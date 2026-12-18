# DIAG-SGT-925. Synthetic timelines validate parsing, not game performance.
from io import StringIO
import unittest
from track_summary import summarize


def sample(start=0, section=1, flags=0, complete=True):
    yield f"M,{start},0,0,0,{section}"
    yield f"K,{start},1,2160,60,{flags}"
    for i in range(400):
        t, ident = start + i / 50, 1000 * start + i
        yield f"F,{t},20,4500,60,{ident}"
        yield f"C,2,1,100,1000,{ident}"
        yield f"W,1,2,3,4,{ident}"
    if complete:
        yield f"M,{start+8},0,0,0,0"
    for i in range(400):
        t = start + i / 50
        yield f"T,{t-0.02:.4f},{t},12,2,{i+7000}"


def analyze(*parts):
    lines = ["kind,t0,t1,t2,t3,arg"]
    for part in parts:
        lines.extend(part)
    return summarize(StringIO("\n".join(lines)))


class TestSummary(unittest.TestCase):
    def test_late_completions_and_separate_clocks(self):
        a, b = analyze(sample(), sample(10, 2))["windows"]
        self.assertEqual((a["section"], b["section"]), ("open", "stands"))
        for w in (a, b):
            self.assertEqual(w["issues"], [])
            self.assertEqual(w["fps"], 50)
            self.assertEqual(w["p95_ms"], 20)
            self.assertEqual(w["measured_gpu_ms_per_present"], 12)
            self.assertEqual(w["gpu_wait_ms_mean"], 1)
            self.assertEqual(w["pipeline_builds_mean"], 2)

    def test_short_window_and_wrong_config(self):
        r = analyze(sample(flags=2, complete=False), ["T,1,nonsense"])
        self.assertEqual(r["malformed_rows"], 1)
        self.assertEqual(len(r["windows"][0]["issues"]), 2)
        self.assertNotIn("fps", r["windows"][0])

    def test_dropouts(self):
        clean = [r for r in sample() if not r.startswith(("T,", "F,2.0,"))]
        w = analyze(clean)["windows"][0]
        self.assertIn("No resolved GPU timestamps", w["issues"])
        self.assertIn("Incomplete frame coverage", w["issues"])

    def test_unmarked(self):
        with self.assertRaises(ValueError):
            analyze(["P,1,2,3,4,1"])


if __name__ == "__main__":
    unittest.main()
