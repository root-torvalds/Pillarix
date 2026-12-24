use crate::svc::{self, SvcMsg, SvcReply, SvcReq};

use super::errno::EFAULT;
use super::uaccess::{
    copy_bytes_to_user, copy_from_user, copy_user_bytes_in, copy_user_cstr,
    user_range_writable, write_to_user, KernelBuf,
};

pub(crate) fn svc_register(name_ptr: u64, max_msg: i32) -> i64 {
    let mut nbuf = [0u8; svc::SVC_NAME_LEN];
    let Some(name) = copy_user_cstr(name_ptr, &mut nbuf) else {
        return EFAULT;
    };
    svc::svc_register(name, max_msg)
}

pub(crate) fn svc_call(name_ptr: u64, msg_ptr: u64) -> i64 {
    let mut nbuf = [0u8; svc::SVC_NAME_LEN];
    let Some(name) = copy_user_cstr(name_ptr, &mut nbuf) else {
        return EFAULT;
    };
    let Some(mut msg) = copy_from_user::<SvcMsg>(msg_ptr) else {
        return EFAULT;
    };

    let out_cap = msg.out_cap as usize;
    if !user_range_writable(msg.out_ptr, msg.out_cap as u64) {
        return EFAULT;
    }
    let Some(mut out_buf) = KernelBuf::new_zeroed(out_cap) else {
        return EFAULT;
    };

    let res = copy_user_bytes_in(msg.data_ptr, msg.data_len as u64, |in_slice| {
        svc::svc_call_kernel(
            name,
            msg.op,
            [msg.arg0, msg.arg1, msg.arg2, msg.arg3],
            in_slice,
            out_buf.as_mut_slice(),
        )
    });

    match res {
        Some(Ok((ret, olen))) => {
            let copy_len = olen.min(out_cap);
            if copy_len > 0 && !copy_bytes_to_user(msg.out_ptr, &out_buf.as_slice()[..copy_len]) {
                return EFAULT;
            }
            msg.out_len = copy_len as u32;
            let _ = write_to_user(msg_ptr, &msg);
            ret
        }
        Some(Err(e)) => e,
        None => EFAULT,
    }
}

pub(crate) fn svc_recv(svc_id: usize, req_ptr: u64) -> i64 {
    let mut req = unsafe { core::mem::zeroed::<SvcReq>() };
    let r = svc::svc_recv(svc_id, &mut req);
    if r == 0 && !write_to_user(req_ptr, &req) {
        return EFAULT;
    }
    r
}

pub(crate) fn svc_reply(svc_id: usize, req_id: usize, rep_ptr: u64) -> i64 {
    let Some(rep) = copy_from_user::<SvcReply>(rep_ptr) else {
        return EFAULT;
    };
    svc::svc_reply(svc_id, req_id, rep.ret_val, rep.out_len)
}

pub(crate) fn svc_exists(name_ptr: u64) -> i64 {
    let mut nbuf = [0u8; svc::SVC_NAME_LEN];
    let Some(name) = copy_user_cstr(name_ptr, &mut nbuf) else {
        return 0;
    };
    i64::from(svc::svc_exists(name))
}
