#pragma once
#include "xrr_net_rpc.h"  // XrrMsgType
#include "xrCore/_stl_extensions.h"

class XrrSendChannel
{
public:
    virtual ~XrrSendChannel() = default;
    virtual void send_rpc_to(u64 netid, XrrMsgType type, const xr_vector<u8>& payload) = 0;
    virtual void send_rpc_all(XrrMsgType type, const xr_vector<u8>& payload) = 0;
    virtual void send_rpc_all_unreliable(XrrMsgType type, const xr_vector<u8>& payload) = 0;
    virtual u64  get_my_snetid() const = 0;
};
