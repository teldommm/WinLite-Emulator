//! WINLITE-XInput: replacement XInput DLLs for WinLite's Wine, answering from the WINLITE slot
//! files (see src/win/mod.rs for the whole story).
//!
//! * [`reader`]  the slot-file reader and the XInput mapping
//! * [`logic`]   keystroke mapping, rumble send policy, the rumble and status datagrams
//! * `win`       the DLL itself (Windows targets only)

#![cfg_attr(not(test), no_std)]

pub mod logic;
pub mod reader;

#[cfg(all(windows, not(test)))]
pub mod win;
