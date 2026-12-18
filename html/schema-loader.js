/* OMS1 uses the same packed records as the 8051. OM_LAYOUT contains the
 * exact size, CRC, type names and display metadata for this build. */
function decodeSchema(buffer, layout) {
    var bytes = new Uint8Array(buffer), v = new DataView(buffer), crc = 0;
    function check(ok) {
        if (!ok) throw Error("Schema mismatch");
    }
    function u16(i) {
        return v.getUint16(i, true);
    }
    check(bytes.length === layout[0] && v.getUint32(0) === 0x4f4d5331);
    for (var i = 0; i < bytes.length; i++) {
        crc ^= bytes[i];
        for (var j = 0; j < 8; j++) crc = crc & 1 ? (crc >>> 1) ^ 0xa001 : crc >>> 1;
    }
    check(crc === layout[1]);
    var f = 12 + u16(4) * 5, enums = f + u16(6) * 6,
        limits = enums + u16(8) * 2, strings = limits + u16(10) * 8;
    var pool = new TextDecoder().decode(bytes.subarray(strings));
    function text(p, list) {
        var end = pool.indexOf(list ? "\0\0" : "\0", p);
        check(end >= p);
        return pool.slice(p, end).replace(/\0/g, " ");
    }
    var schema = {};
    for (var n = 0; n < u16(4); n++) {
        var row = 12 + n * 5, state = bytes[row + 3], id = bytes[row + 2];
        var name = (state ? "state." : "") + text(u16(row)).replace(/\.\x23/g, "");
        var meta = layout[3][n], o = {f: {}}, keys = {};
        if (id) o.o = (state ? "s" : "") + id;
        if (meta.i) o.i = meta.i;
        if (meta.n) o.n = meta.n;
        if (meta.w) o.w = meta.w;
        for (var k = 0; k < bytes[row + 4]; k++, f += 6) {
            var key = text(u16(f)), tw = bytes[f + 3], arg = bytes[f + 5],
                type = layout[2][(tw & 31) - 1], ex = meta[k] || [null, "", ""];
            var a = null, b = null;
            if (type === "e" || type === "f") {
                a = text(u16(enums + 2 * arg), true);
            } else if ((type === "n" && (tw & 31) !== 5) || type === "tz") {
                var bias = (tw & 31) >= 17 ? 32768 : 0;
                a = v.getUint32(limits + 8 * arg, true) - bias;
                b = v.getUint32(limits + 8 * arg + 4, true) - bias;
            } else if (["d", "s", "p", "m", "mac", "pt"].includes(type)) a = arg;
            var data = [type, a, b, ex[0], (tw >> 5) & 3, "", ex[1], ex[2]];
            while (data.length && !data[data.length - 1]) data.pop();
            o.f[key] = data;
            if (bytes[f + 2]) keys[key] = bytes[f + 2];
        }
        if (Object.keys(keys).length) o.k = keys;
        schema[name] = o;
    }
    check(f === enums);
    return schema;
}

function startUI(run) {
    fetch("/schema.bin", {cache: "no-store"}).then(function(r) {
        if (!r.ok || r.redirected) throw Error();
        return r.arrayBuffer();
    }).then(function(b) {
        return decodeSchema(b, OM_LAYOUT);
    }).catch(function() {
        document.body.textContent = "Cannot load switch schema. Reload or sign in again.";
    }).then(function(schema) {
        if (schema) run(schema);
    });
}
