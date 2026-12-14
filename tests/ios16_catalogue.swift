// SPDX-License-Identifier: Apache-2.0
import Foundation

@main struct TestCatalogue16 {
    static func main() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        let id = "0100ABCDEF012345"
        let prog = root.appendingPathComponent("games/\(id)/program")
        try FileManager.default.createDirectory(at: prog, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let path = root.appendingPathComponent("s2a_catalogue.json")
        func read() -> Catalogue { Catalogue.load(path: path.path, programRoot: root.appendingPathComponent("games")) }
        precondition(read().tiles.isEmpty && !read().problems.isEmpty)
        try Data(#"{"schema":2,"games":[]}"#.utf8).write(to: path)
        precondition(!read().problems.isEmpty)
        let entry = #"{"title_id":"0100ABCDEF012345","name":"原版"}"#
        try Data("{\"schema\":1,\"games\":[\(entry),\(entry)]}".utf8).write(to: path)
        precondition(read().tiles.map(\.title) == ["原版"] && read().problems.count == 1)
        let overlay = prog.appendingPathComponent("catalogue.json")
        try Data(#"{"title_id":"0100ABCDEF012345","name":"新版","dir":"v-1","state":"needs_game_data"}"#.utf8).write(to: overlay)
        let updated = read()
        precondition(updated.tiles.map(\.title) == ["新版"] && updated.tiles.first?.state == .needsGameData)
        try Data(#"{"title_id":"0100ABCDEF012345","name":"无效","dir":"../"}"#.utf8).write(to: overlay)
        precondition(read().tiles.map(\.title) == ["原版"] && read().problems.count == 2)
        print("目录回归通过：缺失、版本、去重、覆盖和非法版本目录")
    }
}
