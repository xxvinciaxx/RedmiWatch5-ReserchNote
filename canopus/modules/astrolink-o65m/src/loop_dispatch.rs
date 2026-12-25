//! libuv wake bridge across NuttX task-group fd tables.
//! Firmware addresses and structure offsets come from `crate::abi`.
use crate::abi;
#[cfg(not(feature = "legacy-btm-gap"))]
use core::mem;
use core::sync::atomic::{AtomicU32, Ordering};
#[cfg(not(feature = "legacy-btm-gap"))]
use core::{ffi::c_void, ptr};

#[cfg(not(feature = "legacy-btm-gap"))]
macro_rules! fw {
    ($address:expr, $ty:ty) => {
        mem::transmute::<usize, $ty>($address | 1)
    };
}

/// An independently owned pipe file, never a borrowed numeric descriptor.
/// Its enclosing owner must serialize producers and exclude close during send.
#[repr(C, align(8))]
pub(crate) struct PipeWake {
    file: [u64; 4],
    open: bool,
}
#[cfg(feature = "legacy-btm-gap")]
#[path = "n66_file_capture.rs"]
mod n66_capture;

impl PipeWake {
    pub(crate) const EMPTY: Self = Self {
        file: [0; 4],
        open: false,
    };

    /// Resolve the fd on its loop's owning task, retain it, then duplicate it
    /// into independent storage before releasing the table-slot reference.
    pub(crate) unsafe fn capture_current(&mut self, loop_pointer: usize) -> Result<(), i32> {
        if self.open {
            return Ok(());
        }
        #[cfg(feature = "legacy-btm-gap")]
        {
            let result = n66_capture::capture_current(self.file.as_mut_ptr().cast(), loop_pointer);
            self.open = result == 0;
            if result == 0 {
                Ok(())
            } else {
                Err(result)
            }
        }
        #[cfg(feature = "target-redmi-watch-6-3-100-043")]
        {
            let read_fd = ptr::read_unaligned((loop_pointer + abi::LOOP_READ_FD) as *const i32);
            let write_fd = ptr::read_unaligned((loop_pointer + abi::LOOP_WRITE_FD) as *const i32);
            if read_fd < 0 || write_fd < 0 || read_fd == write_fd {
                return Err(-9);
            }
            let mut files = [ptr::null_mut::<c_void>(); 2];
            let result = (|| {
                for (fd, file) in [read_fd, write_fd].into_iter().zip(files.iter_mut()) {
                    let status = fw!(
                        abi::F_FS_GETFILEP,
                        unsafe extern "C" fn(i32, *mut *mut c_void) -> i32
                    )(fd, file);
                    if status != 0 {
                        return Err(status);
                    }
                }
                if !pipe_pair(files[0], files[1]) {
                    return Err(-9);
                }
                self.duplicate(files[1])
            })();
            for file in files {
                if !file.is_null() {
                    fw!(abi::F_FS_PUTFILEP, unsafe extern "C" fn(*mut c_void) -> i32)(file);
                }
            }
            result
        }
        #[cfg(not(any(feature = "legacy-btm-gap", feature = "target-redmi-watch-6-3-100-043")))]
        {
            let fd = ptr::read_unaligned((loop_pointer + abi::LOOP_WRITE_FD) as *const i32);
            let mut source = ptr::null_mut::<c_void>();
            let result = fw!(
                abi::F_FS_GETFILEP,
                unsafe extern "C" fn(i32, *mut *mut c_void) -> i32
            )(fd, &mut source);
            if result != 0 {
                return Err(result);
            }
            let result = self.duplicate(source);
            fw!(abi::F_FS_PUTFILEP, unsafe extern "C" fn(*mut c_void) -> i32)(source);
            result
        }
    }

    /// Resolve N66's process-lifetime btservice file table by pipe identity.
    #[cfg(feature = "legacy-btm-gap")]
    pub(crate) unsafe fn capture_btservice(&mut self, loop_pointer: usize) -> Result<(), i32> {
        if self.open {
            return Ok(());
        }
        let result = n66_capture::capture_btservice(self.file.as_mut_ptr().cast(), loop_pointer);
        self.open = result == 0;
        if result == 0 {
            Ok(())
        } else {
            Err(result)
        }
    }

    /// Resolve a process-lifetime default loop by its owning task's TLS
    /// identity, not by the caller's fd table or a fixed PID.
    #[cfg(not(any(feature = "legacy-btm-gap", feature = "target-redmi-watch-6-3-100-043")))]
    pub(crate) unsafe fn capture_default_loop(&mut self, loop_pointer: usize) -> Result<(), i32> {
        if self.open {
            return Ok(());
        }
        let key = ptr::read_volatile(abi::D_UV_KEY as *const u32);
        if key > abi::UV_KEY_LIMIT || loop_pointer == 0 {
            return Err(-95);
        }
        let mut lookup = Lookup {
            loop_pointer,
            key,
            read: ptr::null_mut(),
            write: ptr::null_mut(),
        };
        fw!(
            abi::F_NXSCHED_FOREACH,
            unsafe extern "C" fn(unsafe extern "C" fn(usize, *mut Lookup), *mut Lookup)
        )(find_loop_files, &mut lookup);
        let result = if pipe_pair(lookup.read, lookup.write) {
            self.duplicate(lookup.write)
        } else {
            Err(-9)
        };
        // No driver close or duplication runs inside nxsched_foreach's
        // scheduler/interrupt critical section. Only pinned files escape it.
        for file in [lookup.read, lookup.write] {
            if !file.is_null() {
                fw!(abi::F_FS_PUTFILEP, unsafe extern "C" fn(*mut c_void) -> i32)(file);
            }
        }
        result
    }

    /// `source` must be pinned by its owning filelist reference for this call.
    #[cfg(not(feature = "legacy-btm-gap"))]
    pub(crate) unsafe fn duplicate(&mut self, source: *mut c_void) -> Result<(), i32> {
        let copied = fw!(
            abi::F_FILE_DUP3,
            unsafe extern "C" fn(*mut c_void, *mut c_void, i32) -> i32
        )(source, self.file.as_mut_ptr().cast(), 0);
        self.open = copied == 0;
        if copied == 0 {
            Ok(())
        } else {
            #[cfg(any(
                feature = "target-redmi-watch-5-esim-3-110-078",
                feature = "target-redmi-watch-6-3-100-043",
                feature = "target-xiaomi-band-10-3-1-28",
                feature = "target-xiaomi-band-10-3-1-33"
            ))]
            {
                // O66/P65 roll back inode ownership on open failure but leave
                // destination fields. A retry must not close that unowned file.
                self.file = [0; 4];
            }
            Err(copied)
        }
    }

    pub(crate) unsafe fn close(&mut self) {
        if self.open {
            self.open = false;
            #[cfg(feature = "legacy-btm-gap")]
            n66_capture::release_owned(self.file.as_mut_ptr().cast());
            #[cfg(not(feature = "legacy-btm-gap"))]
            fw!(abi::F_FILE_CLOSE, unsafe extern "C" fn(*mut c_void) -> i32)(
                self.file.as_mut_ptr().cast(),
            );
        }
    }

    /// Preserve this firmware's uv_async_send busy/pending protocol while
    /// writing the retained pipe directly. The handle and file must be pinned.
    pub(crate) unsafe fn signal(&mut self, handle: *mut u32) -> i32 {
        if !self.open || handle.is_null() {
            return -9;
        }
        #[cfg(feature = "legacy-btm-gap")]
        {
            // N66 has only the pending flag, no busy counter. Preserve that
            // protocol, but never let uv_async_send resolve the target fd in
            // the producer's foreign group: write the captured file directly.
            let pending = &*handle.add(abi::ASYNC_PENDING_WORD).cast::<AtomicU32>();
            let mut result = 0;
            if pending.swap(1, Ordering::AcqRel) == 0 {
                let byte = 1u8;
                loop {
                    let written = abi::write_byte(self.file.as_mut_ptr().cast(), byte);
                    if written == -4 {
                        continue;
                    }
                    if written != 1 && written != -11 {
                        result = if written < 0 { written as i32 } else { -5 };
                        pending.store(0, Ordering::Release);
                    }
                    break;
                }
            }
            result
        }
        #[cfg(not(feature = "legacy-btm-gap"))]
        {
            let busy = &*handle.add(abi::ASYNC_BUSY_WORD).cast::<AtomicU32>();
            let pending = &*handle.add(abi::ASYNC_PENDING_WORD).cast::<AtomicU32>();
            if pending.load(Ordering::Acquire) != 0 {
                return 0;
            }
            // The busy/pending protocol belongs to the newer retained-file bridge.
            busy.fetch_add(1, Ordering::AcqRel);
            let mut result = 0;
            if pending.swap(1, Ordering::AcqRel) == 0 {
                let byte = 1u8;
                loop {
                    let written = abi::write_byte(self.file.as_mut_ptr().cast(), byte);
                    if written == -4 {
                        continue;
                    }
                    if written != 1 && written != -11 {
                        result = if written < 0 { written as i32 } else { -5 };
                        pending.store(0, Ordering::Release);
                    }
                    break;
                }
            }
            busy.fetch_sub(1, Ordering::AcqRel);
            result
        }
    }
}

#[cfg(not(any(feature = "legacy-btm-gap", feature = "target-redmi-watch-6-3-100-043")))]
struct Lookup {
    loop_pointer: usize,
    key: u32,
    read: *mut c_void,
    write: *mut c_void,
}
#[cfg(not(any(feature = "legacy-btm-gap", feature = "target-redmi-watch-6-3-100-043")))]
fn ram_pointer(address: usize) -> bool {
    #[cfg(feature = "target-redmi-watch-5-esim-3-110-078")]
    let in_ram = (0x60000000..0x80000000).contains(&address);
    #[cfg(not(feature = "target-redmi-watch-5-esim-3-110-078"))]
    let in_ram = (0x20000000..0x40000000).contains(&address);
    in_ram && address & 3 == 0
}
#[cfg(not(feature = "legacy-btm-gap"))]
unsafe fn word(address: usize) -> usize {
    ptr::read_unaligned(address as *const usize)
}
#[cfg(not(any(feature = "legacy-btm-gap", feature = "target-redmi-watch-6-3-100-043")))]
unsafe extern "C" fn find_loop_files(tcb: usize, lookup: *mut Lookup) {
    let lookup = &mut *lookup;
    if !lookup.read.is_null() || !lookup.write.is_null() || tcb == 0 {
        return;
    }
    let tls = word(tcb + abi::TCB_TLS);
    if !ram_pointer(tls) {
        return;
    }
    let taskinfo = word(tls);
    if !ram_pointer(taskinfo) {
        return;
    }
    let uvstate =
        word(taskinfo + abi::TASKINFO_UVSTATE + abi::TASKINFO_UVSTATE_STRIDE * lookup.key as usize);
    if !ram_pointer(uvstate) || word(uvstate + abi::UVSTATE_LOOP) != lookup.loop_pointer {
        return;
    }
    let group = word(tcb + abi::TCB_GROUP);
    if !ram_pointer(group) {
        return;
    }
    let filelist = group + abi::GROUP_FILELIST;
    let count = ptr::read_unaligned(filelist as *const u8) as i32 * abi::FILELIST_ROW as i32;
    let read_fd = ptr::read_unaligned((lookup.loop_pointer + abi::LOOP_READ_FD) as *const i32);
    let write_fd = ptr::read_unaligned((lookup.loop_pointer + abi::LOOP_WRITE_FD) as *const i32);
    if read_fd < 0 || write_fd < 0 || read_fd >= count || write_fd >= count || read_fd == write_fd {
        return;
    }
    let get_filep = |fd: i32| -> *mut c_void {
        if abi::F_FILES_GETFILEP != 0 {
            fw!(
                abi::F_FILES_GETFILEP,
                unsafe extern "C" fn(usize, i32) -> *mut c_void
            )(filelist, fd)
        } else {
            // Exact inlined NuttX files_getfilep (e.g. o65m 3.110.078 fs_getfilep 0x60b721d8):
            // runs inside nxsched_foreach critical section, validates inode + f_refs,
            // and retains f_refs (+4) to pair with the post-foreach fs_putfilep call.
            let rows = word(filelist + 4);
            if !ram_pointer(rows) {
                return ptr::null_mut();
            }
            let row = word(rows + ((fd as usize >> 3) << 2));
            if !ram_pointer(row) {
                return ptr::null_mut();
            }
            let file = row + ((fd as usize & 7) << 5);
            if word(file + abi::FILE_INODE) == 0 {
                return ptr::null_mut();
            }
            let refs = ptr::read_volatile((file + 4) as *const u32);
            if refs == 0 {
                return ptr::null_mut();
            }
            ptr::write_volatile((file + 4) as *mut u32, refs + 1);
            file as *mut c_void
        }
    };
    lookup.read = get_filep(read_fd);
    lookup.write = get_filep(write_fd);
}
#[cfg(not(feature = "legacy-btm-gap"))]
unsafe fn pipe_pair(read: *mut c_void, write: *mut c_void) -> bool {
    if read.is_null() || write.is_null() {
        return false;
    }
    let read_flags = word(read as usize);
    let write_flags = word(write as usize);
    let inode = word(read as usize + abi::FILE_INODE);
    inode != 0
        && inode == word(write as usize + abi::FILE_INODE)
        && read_flags & 1 != 0
        && write_flags & 2 != 0
        && write_flags & 0x40 != 0
        && word(inode + abi::FILE_INODE) == abi::INODE_OPS_PIPE
}
