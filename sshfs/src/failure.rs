pub fn transport_failure(code: i32) -> bool {
    use windows_sys::Win32::Foundation::*;
    matches!(
        code as u32,
        ERROR_BAD_NETPATH
            | ERROR_NETNAME_DELETED
            | ERROR_BAD_NET_NAME
            | ERROR_SEM_TIMEOUT
            | ERROR_NETWORK_UNREACHABLE
            | ERROR_CONNECTION_UNAVAIL
            | ERROR_NOT_CONNECTED
            | ERROR_DEVICE_NOT_CONNECTED
            | ERROR_TIMEOUT
            | ERROR_UNEXP_NET_ERR
            | ERROR_CONNECTION_ABORTED
            | ERROR_IO_DEVICE
    )
}

#[test]
fn unrelated_error_cannot_trigger_remount() {
    assert!(!transport_failure(5));
    assert!(!transport_failure(1237));
    assert!(!transport_failure(-1));
    assert!(transport_failure(1460));
    assert!(transport_failure(64));
}
