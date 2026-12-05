#pragma once

// StudioSpace's own transitions, registered in libobs next to the stock ones:
//  - "studiospace_ruban": the charter's blue ribbon sweeps across the picture
//    and reveals the next shot behind it;
//  - "studiospace_zoom": the current shot punches in, the next one lands from
//    a zoom (a lossless "zoom in the scene", no camera move needed).
namespace transitions {
void registerAll();
}
