// Pack all 3 standee vertex/index streams and prints used in the ASI into a local 3D viewer.
const fs = require("node:fs");
const path = require("node:path");
const root = path.resolve(__dirname, "..");
const asset = file => fs.readFileSync(path.join(root, "assets", file));

const specs = [
  { name: "摸肚子",   mesh: "standee_mesh.bin",   print: "standee_print.png",   scale: 1.00 },
  { name: "马步招手", mesh: "standee_mesh_1.bin", print: "standee_print_1.png", scale: 0.88 },
  { name: "握拳全身", mesh: "standee_mesh_2.bin", print: "standee_print_2.png", scale: 1.00 },
];

const variants = specs.map(s => {
  const m = asset(s.mesh);
  const p = asset(s.print);
  return {
    name: s.name,
    scale: s.scale,
    tris: m.readUInt32LE(4) / 3,
    mesh: m.toString("base64"),
    print: p.toString("base64"),
  };
});

const html = fs.readFileSync(path.join(__dirname, "viewer.html"), "utf8")
  .replace("@@VARIANTS@@", JSON.stringify(variants))
  .replace("@@FALLBACK_PRINT@@", variants[0].print);
fs.writeFileSync(path.join(root, "preview.html"), html);
console.log("Generated preview.html with", variants.length, "variants");
