// SPDX-License-Identifier: Apache-2.0
import SwiftUI
import UIKit

// 只有兼容目标会编译此文件。原版宿主仍使用 S2ArmShellHostView。
@MainActor private final class LibraryModel: ObservableObject {
    let path: String
    @Published var catalogue: Catalogue?
    @Published var revision = 0
    init(path: String) { self.path = path }

    #if S2A_FULL_HOST16
    @Published private(set) var actions: [String: LibraryAction] = [:]
    @Published var notice: String?

    // 主线程使用 app.m 的实装判据，保留清单中的原始状态供下一轮重判。
    private func action(for tile: GameTile) -> LibraryAction {
        guard isTitleID(tile.id) else { return .blocked("游戏编号无效") }
        let id = tile.id
        switch s2a_shell_game_install_state(id) {
        case 1, 4: break
        case 2:
            if s2a_shell_install_wait() != 0 { return .blocked("正在检查或解包…") }
            if let error = s2a_shell_install_failure(id) { return .install("重试解包 · " + String(cString: error)) }
            return .install("解开资源包")
        case 3: return .blocked("等待传输完成")
        case 5: return .blocked("请重新连接游戏来源")
        default: if tile.state == .playable { return .data }
        }
        switch tile.state {
        case .needsGameData: return .data
        case .needsProgram: return .program
        case .needsLegacyUpdate, .needsGameUpdate: return .blocked("请在电脑上更新游戏")
        case .needsAppUpdate: return .blocked("请更新应用")
        case .needsCertificate: return .certificate
        case .sourceOffline: return .blocked("请重新连接游戏来源")
        case .installing: return .blocked("安装中")
        case .broken(let reason, _, _): return .blocked(reason.isEmpty ? "清单异常" : reason)
        case .playable:
            guard s2a_shell_game_needs_host_update(id) == 0 else { return .blocked("请在电脑上更新游戏") }
            switch s2a_shell_game_sign_state(id) {
            case 0: return .play
            case 1...4, 6: return .certificate
            case 5: return .blocked("请从电脑重装游戏")
            case 7: return .blocked("签名与应用标识不匹配，请从电脑重装")
            default: return .blocked("无法确定签名状态")
            }
        }
    }

    func refreshActions() {
        var next: [String: LibraryAction] = [:]
        for tile in catalogue?.tiles ?? [] { next[tile.id] = action(for: tile) }
        if next != actions { actions = next }
    }

    func perform(_ tile: GameTile, expected: LibraryAction) {
        guard let current = catalogue?.tiles.first(where: { $0.id == tile.id }),
              action(for: current) == expected else { refreshActions(); return }
        switch expected {
        case .program: s2a_shell_pick_s2arm(current.id)
        case .data: s2a_shell_pick_game_data(current.id)
        case .certificate: s2a_shell_cert_get()
        case .install:
            if s2a_shell_install_game(current.id) == 0 { notice = "资源包暂时无法解开，请刷新后重试。" }
            refreshActions()
        case .play:
            setenv("S2A_GAME_NAME", current.title, 1)
            if s2a_shell_play(current.id) == 0 { notice = "启动入口未就绪，请重新打开应用。" }
        case .blocked: break
        }
    }
    #endif

    func reload() async {
        let path = self.path
        let result = await Task.detached(priority: .userInitiated) { Catalogue.load(path: path) }.value
        guard !Task.isCancelled else { return }
        catalogue = result
        #if S2A_FULL_HOST16
        refreshActions()
        #endif
    }
}

#if S2A_FULL_HOST16
private enum LibraryAction: Equatable {
    case program, data, certificate, play
    case install(String), blocked(String)

    var title: String {
        switch self {
        case .program: return "导入 .s2arm"
        case .data: return "补充游戏数据"
        case .certificate: return "获取签名证书"
        case .play: return "开始游戏"
        case .install(let text), .blocked(let text): return text
        }
    }
}
#endif

@MainActor private struct LibraryScreen: View {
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
                                    #if S2A_FULL_HOST16
                                    if !tile.subtitle.isEmpty { Text(tile.subtitle).font(.caption) }
                                    if let action = model.actions[tile.id] {
                                        if case .blocked = action {
                                            Text(action.title).font(.caption).foregroundStyle(.secondary)
                                        } else {
                                            Button(action.title) { model.perform(tile, expected: action) }
                                                .buttonStyle(.bordered).controlSize(.small)
                                        }
                                    }
                                    #else
                                    Text([tile.subtitle, status(tile)].filter { !$0.isEmpty }.joined(separator: " · ")).font(.caption)
                                    #endif
                                }
                            }.padding(.vertical, 3)
                        }
                    } footer: {
                        #if S2A_FULL_HOST16
                        Text("导入 .s2arm 程序包后，将配套的 .img 文件拷入本应用的「放这里导入」文件夹。此版使用实验性 Metal 3 后端，部分游戏可能无法运行。")
                        #else
                        Text("此版本只读取目录和封面，不启动游戏。")
                        #endif
                    }
                    if !catalogue.problems.isEmpty {
                        Text("有 \(catalogue.problems.count) 条目录提示，请检查清单格式和版本。")
                            .font(.footnote).foregroundStyle(.secondary)
                    }
                } else { ProgressView("正在读取目录…") }
            }
            .navigationTitle("游戏库")
            .searchable(text: $query, prompt: "名称或游戏编号")
            #if S2A_FULL_HOST16
            .toolbar {
                ToolbarItem(placement: .navigationBarLeading) {
                    Button("导入 .s2arm") { s2a_shell_pick_s2arm(nil) }
                }
                ToolbarItem(placement: .navigationBarTrailing) {
                    Button("刷新") { model.revision += 1 }
                }
            }
            .onAppear { s2a_shell_library_appeared() }
            .task {
                while !Task.isCancelled {
                    do { try await Task.sleep(nanoseconds: 1_000_000_000) } catch { return }
                    model.refreshActions()
                }
            }
            .alert("游戏库", isPresented: Binding(get: { model.notice != nil }, set: { if !$0 { model.notice = nil } })) {
                Button("好", role: .cancel) { model.notice = nil }
            } message: { Text(model.notice ?? "") }
            #else
            .toolbar { Button("刷新") { model.revision += 1 } }
            #endif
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
