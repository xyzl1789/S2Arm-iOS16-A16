using Ryujinx.Common;
using Ryujinx.Common.Logging;
using Ryujinx.Graphics.Gpu.Memory;
using Ryujinx.Memory;
using System;
using System.Collections.Generic;
using System.IO;

namespace Ryujinx.HLE.HOS.Services.Nv.NvDrvServices.NvMap
{
    internal class NvMapDeviceFile : NvDeviceFile
    {
        // S2Arm: ioctl delegates cached per instance (a method group converted per call allocates every ioctl)
        private IoctlProcessor<NvMapCreate> _s2aCreate1;
        private IoctlProcessor<NvMapFromId> _s2aFromId1;
        private IoctlProcessor<NvMapAlloc> _s2aAlloc1;
        private IoctlProcessor<NvMapFree> _s2aFree1;
        private IoctlProcessor<NvMapParam> _s2aParam1;
        private IoctlProcessor<NvMapGetId> _s2aGetId1;

        private const int FlagNotFreedYet = 1;

        private static readonly NvMapIdDictionary _maps = new();

        internal static void S2AReset()
        {
            _maps.Clear();

            lock (_s2aGuest)
            {
                _s2aGuest.Clear();
                _s2aPending.Clear();
                _s2aPendingCount = 0;
            }
        }

        // S2A：即时存档。句柄号按 +4 顺序分配，恢复时按序重放游戏的 Create，靠「编号与存档时一致」对上游戏内存里记着的句柄号。
        //   S2AFromGuest（直连层）也占号，却不是服务请求、不进日志：不补的话恢复后它的号空着、之后 Create 的号全错一位
        //   （GetId 0x7c / Alloc 0x80… Invalid handle，影片解码拿错位句柄 NvBlit 崩在 sdk 内，#29347a）。
        //   存档时存下它占过的每个号（含后来被游戏 Free 掉的：重放里那条 Free 照样删它），重放时编号一走到这些号就按原号放回
        private static readonly List<(int Id, ulong Address, uint Size)> _s2aGuest = new();
        private static readonly SortedDictionary<int, (ulong Address, uint Size)> _s2aPending = new();
        private static volatile int _s2aPendingCount;
        private const uint S2AGuestMagic = 0x3147564Eu;   // "NVG1"

        public NvMapDeviceFile(ServiceCtx context, IVirtualMemoryManager memory, ulong owner) : base(context, owner)
        {
        }

        public override NvInternalResult Ioctl(NvIoctl command, Span<byte> arguments)
        {
            NvInternalResult result = NvInternalResult.NotImplemented;

            if (command.Type == NvIoctl.NvMapCustomMagic)
            {
                switch (command.Number)
                {
                    case 0x01:
                        result = CallIoctlMethod<NvMapCreate>(_s2aCreate1 ??= Create, arguments);
                        break;
                    case 0x03:
                        result = CallIoctlMethod<NvMapFromId>(_s2aFromId1 ??= FromId, arguments);
                        break;
                    case 0x04:
                        result = CallIoctlMethod<NvMapAlloc>(_s2aAlloc1 ??= Alloc, arguments);
                        break;
                    case 0x05:
                        result = CallIoctlMethod<NvMapFree>(_s2aFree1 ??= Free, arguments);
                        break;
                    case 0x09:
                        result = CallIoctlMethod<NvMapParam>(_s2aParam1 ??= Param, arguments);
                        break;
                    case 0x0e:
                        result = CallIoctlMethod<NvMapGetId>(_s2aGetId1 ??= GetId, arguments);
                        break;
                    case 0x02:
                    case 0x06:
                    case 0x07:
                    case 0x08:
                    case 0x0a:
                    case 0x0c:
                    case 0x0d:
                    case 0x0f:
                    case 0x10:
                    case 0x11:
                        result = NvInternalResult.NotSupported;
                        break;
                }
            }

            return result;
        }

        private NvInternalResult Create(ref NvMapCreate arguments)
        {
            if (arguments.Size == 0)
            {
                Logger.Warning?.Print(LogClass.ServiceNv, $"Invalid size 0x{arguments.Size:x8}!");

                return NvInternalResult.InvalidInput;
            }

            uint size = BitUtils.AlignUp(arguments.Size, (uint)MemoryManager.PageSize);

            arguments.Handle = CreateHandleFromMap(new NvMapHandle(size));

            Logger.Debug?.Print(LogClass.ServiceNv, $"Created map {arguments.Handle} with size 0x{size:x8}!");

            return NvInternalResult.Success;
        }

        private NvInternalResult FromId(ref NvMapFromId arguments)
        {
            NvMapHandle map = GetMapFromHandle(Owner, arguments.Id);

            if (map == null)
            {
                Logger.Warning?.Print(LogClass.ServiceNv, $"Invalid handle 0x{arguments.Handle:x8}!");

                return NvInternalResult.InvalidInput;
            }

            map.IncrementRefCount();

            arguments.Handle = arguments.Id;

            return NvInternalResult.Success;
        }

        private NvInternalResult Alloc(ref NvMapAlloc arguments)
        {
            NvMapHandle map = GetMapFromHandle(Owner, arguments.Handle);

            if (map == null)
            {
                Logger.Warning?.Print(LogClass.ServiceNv, $"Invalid handle 0x{arguments.Handle:x8}!");

                return NvInternalResult.InvalidInput;
            }

            if ((arguments.Align & (arguments.Align - 1)) != 0)
            {
                Logger.Warning?.Print(LogClass.ServiceNv, $"Invalid alignment 0x{arguments.Align:x8}!");

                return NvInternalResult.InvalidInput;
            }

            if ((uint)arguments.Align < MemoryManager.PageSize)
            {
                arguments.Align = (int)MemoryManager.PageSize;
            }

            NvInternalResult result = NvInternalResult.Success;

            if (!map.Allocated)
            {
                map.Allocated = true;

                map.Align = arguments.Align;
                map.Kind = (byte)arguments.Kind;

                uint size = BitUtils.AlignUp(map.Size, (uint)MemoryManager.PageSize);

                ulong address = arguments.Address;

                if (address == 0)
                {
                    // When the address is zero, we need to allocate
                    // our own backing memory for the NvMap.
                    // TODO: Is this allocation inside the transfer memory?
                    result = NvInternalResult.OutOfMemory;
                }

                if (result == NvInternalResult.Success)
                {
                    map.Size = size;
                    map.Address = address;
                }
            }

            return result;
        }

        private NvInternalResult Free(ref NvMapFree arguments)
        {
            NvMapHandle map = GetMapFromHandle(Owner, arguments.Handle);

            if (map == null)
            {
                Logger.Warning?.Print(LogClass.ServiceNv, $"Invalid handle 0x{arguments.Handle:x8}!");

                return NvInternalResult.InvalidInput;
            }

            if (DecrementMapRefCount(Owner, arguments.Handle))
            {
                arguments.Address = map.Address;
                arguments.Flags = 0;
            }
            else
            {
                arguments.Address = 0;
                arguments.Flags = FlagNotFreedYet;
            }

            arguments.Size = map.Size;

            return NvInternalResult.Success;
        }

        private NvInternalResult Param(ref NvMapParam arguments)
        {
            NvMapHandle map = GetMapFromHandle(Owner, arguments.Handle);

            if (map == null)
            {
                Logger.Warning?.Print(LogClass.ServiceNv, $"Invalid handle 0x{arguments.Handle:x8}!");

                return NvInternalResult.InvalidInput;
            }

            switch (arguments.Param)
            {
                case NvMapHandleParam.Size:
                    arguments.Result = (int)map.Size;
                    break;
                case NvMapHandleParam.Align:
                    arguments.Result = map.Align;
                    break;
                case NvMapHandleParam.Heap:
                    arguments.Result = 0x40000000;
                    break;
                case NvMapHandleParam.Kind:
                    arguments.Result = map.Kind;
                    break;
                case NvMapHandleParam.Compr:
                    arguments.Result = 0;
                    break;

                // Note: Base is not supported and returns an error.
                // Any other value also returns an error.
                default:
                    return NvInternalResult.InvalidInput;
            }

            return NvInternalResult.Success;
        }

        private NvInternalResult GetId(ref NvMapGetId arguments)
        {
            NvMapHandle map = GetMapFromHandle(Owner, arguments.Handle);

            if (map == null)
            {
                Logger.Warning?.Print(LogClass.ServiceNv, $"Invalid handle 0x{arguments.Handle:x8}!");

                return NvInternalResult.InvalidInput;
            }

            arguments.Id = arguments.Handle;

            return NvInternalResult.Success;
        }

        public override void Close()
        {
            // TODO: refcount NvMapDeviceFile instances and remove when closing
            // _maps.TryRemove(GetOwner(), out _);
        }

        internal static int CreateHandleFromMap(NvMapHandle map)
        {
            int handle = _maps.Add(map);

            if (_s2aPendingCount != 0)
            {
                S2AFillPending();
            }

            return handle;
        }

        private static bool DeleteMapWithHandle(ulong pid, int handle)
        {
            return _maps.Delete(handle) != null;
        }

        public static void IncrementMapRefCount(ulong pid, int handle)
        {
            GetMapFromHandle(pid, handle)?.IncrementRefCount();
        }

        public static bool DecrementMapRefCount(ulong pid, int handle)
        {
            NvMapHandle map = GetMapFromHandle(pid, handle);

            if (map == null)
            {
                return false;
            }

            if (map.DecrementRefCount() <= 0)
            {
                DeleteMapWithHandle(pid, handle);

                Logger.Debug?.Print(LogClass.ServiceNv, $"Deleted map {handle}!");

                return true;
            }
            else
            {
                return false;
            }
        }

        public static NvMapHandle GetMapFromHandle(ulong pid, int handle)
        {
            return _maps.Get(handle);
        }

        // S2A：直连模式下游戏的 NVN 驱动不跑，内存池没有 nvmap 句柄。nvnTextureGetNvRmSurfaceNVX 要把纹理交给 NvRm（视频解码 / VIC）时，
        // 按池的客体地址开一个已分配的句柄（等同驱动对池做的 Create + Alloc），Host1x 映射这个句柄就写到池里
        public static int S2AFromGuest(ulong address, uint size)
        {
            uint aligned = BitUtils.AlignUp(size, (uint)MemoryManager.PageSize);

            lock (_s2aGuest)
            {
                int handle = _maps.Add(S2AGuestMap(address, aligned));
                _s2aGuest.Add((handle, address, aligned));

                return handle;
            }
        }

        private static NvMapHandle S2AGuestMap(ulong address, uint aligned) => new(aligned) { Allocated = true, Align = (int)MemoryManager.PageSize, Address = address };

        // 存档：直连层占过的号（号、客体地址、页对齐尺寸），回个数
        internal static int S2AGuestSave(BinaryWriter w)
        {
            lock (_s2aGuest)
            {
                w.Write(S2AGuestMagic);
                w.Write(_s2aGuest.Count);

                foreach ((int id, ulong address, uint size) in _s2aGuest)
                {
                    w.Write(id);
                    w.Write(address);
                    w.Write(size);
                }

                return _s2aGuest.Count;
            }
        }

        // 恢复、重放前：读回要放回的号，编号已走到的先放；之后每次 Create 分完号接着放（CreateHandleFromMap）。格式不对回 -1
        internal static int S2AGuestBegin(BinaryReader r)
        {
            if (r.ReadUInt32() != S2AGuestMagic)
            {
                return -1;
            }

            int n = r.ReadInt32();
            var list = new List<(int Id, ulong Address, uint Size)>(n);

            for (int i = 0; i < n; i++)
            {
                int id = r.ReadInt32();
                ulong address = r.ReadUInt64();
                uint size = r.ReadUInt32();
                list.Add((id, address, size));
            }

            return S2AGuestBegin(list);
        }

        // 同上，号表来自别处（旧快照没有 nvmap.bin：从恢复好的游戏内存里直连层池对象读，SnapLog.BeginNvGuest）；尺寸按页对齐（同 S2AFromGuest）
        internal static int S2AGuestBegin(IReadOnlyList<(int Id, ulong Address, uint Size)> list)
        {
            lock (_s2aGuest)
            {
                _s2aPending.Clear();

                foreach ((int id, ulong address, uint size) in list)
                {
                    _s2aPending[id] = (address, BitUtils.AlignUp(size, (uint)MemoryManager.PageSize));
                }

                _s2aPendingCount = _s2aPending.Count;
            }

            S2AFillPending();

            return list.Count;
        }

        // 重放完：还没放的（存档时最后一次 Create 之后才占的号）按号放回。回 (放了几个, 其中号与顺序接不上的几个：两边状态分岔)
        internal static (int Placed, int OutOfOrder) S2AGuestEnd()
        {
            lock (_s2aGuest)
            {
                int placed = 0, off = 0;

                foreach ((int id, (ulong address, uint size)) in _s2aPending)
                {
                    if (id != _maps.S2ANext)
                    {
                        off++;
                    }

                    if (_maps.S2AAddAt(id, S2AGuestMap(address, size)))
                    {
                        _s2aGuest.Add((id, address, size));
                        placed++;
                    }
                    else
                    {
                        off++;
                    }
                }

                _s2aPending.Clear();
                _s2aPendingCount = 0;

                return (placed, off);
            }
        }

        private static void S2AFillPending()
        {
            lock (_s2aGuest)
            {
                int id;

                while (_s2aPending.Remove(id = _maps.S2ANext, out (ulong Address, uint Size) g))
                {
                    _maps.S2AAddAt(id, S2AGuestMap(g.Address, g.Size));
                    _s2aGuest.Add((id, g.Address, g.Size));
                }

                _s2aPendingCount = _s2aPending.Count;
            }
        }
    }
}
