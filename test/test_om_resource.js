// Run the decoder in the actual minified application without starting its DOM.
const fs = require("fs"), vm = require("vm"), assert = require("assert");
const [dir, reference] = process.argv.slice(2);
const ctx = vm.createContext({TextDecoder, fetch: () => new Promise(() => {})});
vm.runInContext(fs.readFileSync(reference, "utf8"), ctx);
vm.runInContext(fs.readFileSync(dir + "/html_min/app.js", "utf8"), ctx);
const schema = JSON.parse(fs.readFileSync(dir + "/om/schema-help.json"));
const bytes = Uint8Array.from(fs.readFileSync(dir + "/om/schema.bin"));
const decode = b => ctx.decodeSchema(b.buffer, ctx.OM_LAYOUT);
const got = decode(bytes);
let count = 0;
for (const [obj, spec] of Object.entries(ctx.SCHEMA)) {
    for (const [key, field] of Object.entries(spec.f)) {
        // Build-generated enums are late-bound in the old JS generator.
        const info = schema.objects[obj].fields[key];
        if (field[0] === "e" && !field[1]) field[1] = schema.enums[info.enum].join(" ");
        count++;
    }
}
assert.deepStrictEqual(JSON.parse(JSON.stringify(got)), JSON.parse(JSON.stringify(ctx.SCHEMA)));
assert.throws(() => decode(bytes.slice(1)), /Schema mismatch/);
for (const i of [0, 12, bytes.length - 1]) {
    const bad = bytes.slice();
    bad[i] ^= 1;
    assert.throws(() => decode(bad), /Schema mismatch/);
}
console.log(schema.machine, count, "fields and corrupt resource checks passed");
