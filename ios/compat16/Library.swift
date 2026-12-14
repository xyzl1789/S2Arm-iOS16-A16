// SPDX-License-Identifier: Apache-2.0
import SwiftUI
import UIKit

// 只有兼容目标会编译此文件。原版宿主仍使用 S2ArmShellHostView。
@MainActor private final class LibraryModel: ObservableObject {
    let path: String
    @Published var catalogue: Catalogue?
    @Published var revision = 0
    init(path: String) { self.path = path }

    func reload() async {
        let path = self.path
        let result = await Task.detached(priority: .userInitiated) { Catalogue.load(path: path) }.value
        guard !Task.isCancelled else { return }
        catalogue = result
    }
}

private struct LibraryScreen: View {
    @ObservedObject var model: LibraryModel
    @State private var query = ""

    private func status(_ tile: GameTile) -> String {
        switch tile.state {
        case .broken: return "清单异常"
        case .needsGameData: return "缺少游戏数据"
        case .needsProgram: return "缺少程序包"
        case .needsLegacyUpdate, .needsGameUpdate, .needsAppUpdate: return "需要更新"
        case .needsCertificate: return "需要证书"
        case .sourceOffline: return "来源不在线"
        case .installing: return "安装中"
        case .playable: return "仅供浏览"
        }
    }

    var body: some View {
        NavigationStack {
            List {
                if let catalogue = model.catalogue {
                    let tiles = catalogue.tiles.filter {
                        query.isEmpty || $0.title.localizedCaseInsensitiveContains(query) || $0.id.localizedCaseInsensitiveContains(query)
                    }
                    Section {
                        if tiles.isEmpty {
                            Label(query.isEmpty ? "游戏库为空" : "没有匹配的游戏", systemImage: "rectangle.stack")
                                .foregroundStyle(.secondary)
                        }
                        ForEach(tiles) { tile in
                            HStack(spacing: 12) {
                                if let cover = tile.icon ?? tile.banner {
                                    Image(decorative: cover.cgImage, scale: 1).resizable().scaledToFill()
                                        .frame(width: 56, height: 56).clipShape(RoundedRectangle(cornerRadius: 12))
                                } else {
                                    Image(systemName: "gamecontroller.fill").font(.title2).foregroundStyle(.indigo)
                                        .frame(width: 56, height: 56).background(.indigo.opacity(0.1), in: RoundedRectangle(cornerRadius: 12))
                                }
                                VStack(alignment: .leading, spacing: 4) {
                                    Text(tile.title).font(.headline)
                                    Text(tile.id).font(.caption.monospaced()).foregroundStyle(.secondary)
                                    Text([tile.subtitle, status(tile)].filter { !$0.isEmpty }.joined(separator: " · ")).font(.caption)
                                }
                            }.padding(.vertical, 3)
                        }
                    } footer: {
                        Text("此版本只读取目录和封面，不启动游戏。")
                    }
                    if !catalogue.problems.isEmpty {
                        Text("有 \(catalogue.problems.count) 条目录提示，请检查清单格式和版本。")
                            .font(.footnote).foregroundStyle(.secondary)
                    }
                } else { ProgressView("正在读取目录…") }
            }
            .navigationTitle("游戏库")
            .searchable(text: $query, prompt: "名称或游戏编号")
            .toolbar { Button("刷新") { model.revision += 1 } }
            .onReceive(NotificationCenter.default.publisher(for: UIApplication.didBecomeActiveNotification)) { _ in model.revision += 1 }
            .task(id: model.revision) { await model.reload() }
        }
    }
}

@MainActor private var currentLibrary: LibraryModel?

@MainActor @_cdecl("s2a_shell_library_vc")
public func makeLibrary(_ path: UnsafePointer<CChar>?) -> UnsafeMutableRawPointer {
    let model = LibraryModel(path: path.map { String(cString: $0) } ?? "")
    currentLibrary = model
    s2a_shell_set_refresh_handler({ _ in
        Task { @MainActor in currentLibrary?.revision += 1 }
    }, nil)
    let controller = UIHostingController(rootView: LibraryScreen(model: model))
    return Unmanaged.passRetained(controller as UIViewController).toOpaque()
}
