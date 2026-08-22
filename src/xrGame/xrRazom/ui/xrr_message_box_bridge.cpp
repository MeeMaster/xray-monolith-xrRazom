#include "stdafx.h"
#include "xrRazom/core/xrr_engine_bridge.h"

LPCSTR xrr_message_box_xml_file(LPCSTR box_template)
{
	if (box_template == strstr(box_template, "msg_box_xrr_"))
		return "ui_xrrazom_message_box.xml";

	return "message_box.xml";
}
