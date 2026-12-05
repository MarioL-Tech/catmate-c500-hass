const std = @import("std");

// This feeder accepts only our fixed header and a single application image.
pub const header_size = 62;
pub export const catmate_ota_manufacturer: u16 = 0xfff1;
pub export const catmate_ota_image_type: u16 = 0xc500;

const Stream = struct {
    version: u32,
    total: u32,
    offset: u32 = 0,
    header: [header_size]u8 = undefined,

    fn init(version: u32, total: u32, capacity: u32) ?Stream {
        if (total <= header_size or total - header_size > capacity) return null;
        return .{ .version = version, .total = total };
    }

    // Return the payload suffix of the block, only after validating the header.
    fn receive(self: *Stream, offset: u32, block: []const u8) ?usize {
        if (offset != self.offset or block.len == 0 or block.len > self.total - self.offset) return null;
        const prefix = if (offset < header_size) @min(header_size - offset, block.len) else 0;
        if (prefix != 0) {
            @memcpy(self.header[offset..][0..prefix], block[0..prefix]);
            if (offset + prefix == header_size and !self.validHeader()) return null;
        }
        self.offset += @intCast(block.len);
        return block.len - prefix;
    }

    fn validHeader(self: *const Stream) bool {
        const h = &self.header;
        return std.mem.readInt(u32, h[0..4], .little) == 0x0beef11e and
            std.mem.readInt(u16, h[4..6], .little) == 0x0100 and
            std.mem.readInt(u16, h[6..8], .little) == 56 and
            std.mem.readInt(u16, h[8..10], .little) == 0 and
            std.mem.readInt(u16, h[10..12], .little) == catmate_ota_manufacturer and
            std.mem.readInt(u16, h[12..14], .little) == catmate_ota_image_type and
            std.mem.readInt(u32, h[14..18], .little) == self.version and
            std.mem.readInt(u16, h[18..20], .little) == 2 and
            std.mem.readInt(u32, h[52..56], .little) == self.total and
            std.mem.readInt(u16, h[56..58], .little) == 0 and
            std.mem.readInt(u32, h[58..62], .little) == self.total - header_size;
    }
};

var stream: ?Stream = null;

export fn catmate_ota_parse_begin(version: u32, total: u32, capacity: u32) bool {
    stream = Stream.init(version, total, capacity);
    return stream != null;
}

export fn catmate_ota_parse_block(offset: u32, bytes: [*]const u8, length: u8) i32 {
    if (stream) |*s| {
        if (s.receive(offset, bytes[0..length])) |written| return @intCast(written);
    }
    stream = null;
    return -1;
}

export fn catmate_ota_parse_complete() bool {
    const s = stream orelse return false;
    return s.offset == s.total;
}

fn fixture() [header_size + 5]u8 {
    var image: [header_size + 5]u8 = @splat(0);
    std.mem.writeInt(u32, image[0..4], 0x0beef11e, .little);
    std.mem.writeInt(u16, image[4..6], 0x0100, .little);
    std.mem.writeInt(u16, image[6..8], 56, .little);
    std.mem.writeInt(u16, image[10..12], catmate_ota_manufacturer, .little);
    std.mem.writeInt(u16, image[12..14], catmate_ota_image_type, .little);
    std.mem.writeInt(u32, image[14..18], 2, .little);
    std.mem.writeInt(u16, image[18..20], 2, .little);
    std.mem.writeInt(u32, image[52..56], image.len, .little);
    std.mem.writeInt(u32, image[58..62], 5, .little);
    @memcpy(image[header_size..], "image");
    return image;
}

test "all block widths preserve the exact application payload" {
    const image = fixture();
    for (1..image.len + 1) |width| {
        var parser = Stream.init(2, image.len, 5).?;
        var payload: [5]u8 = undefined;
        var used: usize = 0;
        var offset: usize = 0;
        while (offset < image.len) {
            const end = @min(offset + width, image.len);
            const count = parser.receive(@intCast(offset), image[offset..end]).?;
            @memcpy(payload[used..][0..count], image[end - count .. end]);
            used += count;
            offset = end;
        }
        try std.testing.expectEqual(image.len, parser.offset);
        try std.testing.expectEqualSlices(u8, "image", payload[0..used]);
    }
}

test "invalid identity, version, header, length, and missing or repeated blocks" {
    const image = fixture();
    try std.testing.expect(Stream.init(2, image.len, 4) == null);
    try std.testing.expect(Stream.init(2, header_size, 5) == null);
    for ([_]usize{ 0, 4, 6, 8, 10, 12, 14, 18, 52, 56, 58 }) |index| {
        var corrupt = image;
        corrupt[index] ^= 1;
        var parser = Stream.init(2, image.len, 5).?;
        try std.testing.expect(parser.receive(0, &corrupt) == null);
    }
    var parser = Stream.init(2, image.len, 5).?;
    try std.testing.expectEqual(@as(?usize, 0), parser.receive(0, image[0..10]));
    try std.testing.expect(parser.receive(0, image[0..10]) == null);
    try std.testing.expect(parser.receive(11, image[11..]) == null);
    try std.testing.expect(parser.offset != parser.total);
    try std.testing.expect(parser.receive(10, image[0..]) == null);
}
