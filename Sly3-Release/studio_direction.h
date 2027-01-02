#pragma once

namespace studio_acting {
// Carmelita only. Pass IdTextUsa(stream->id). The sign directs the
// performance, while the voice and facial cues supply its timing.
inline float direction(int usaId) {
    switch (usaId) {
    // Venice patrol, pursuit and interrogation.
    case 1405: case 1407: case 1458: case 1504: case 1508: case 1514:
        return -.35f;
    case 1453: case 1480: case 1493: case 1574: case 1581:
        return -.85f;
    case 1457: case 1507: case 1513: case 1515: case 1517:
        return -.60f;
    case 1460: case 1505: case 1506: case 1509: case 1510: case 1511:
        return .20f; // teasing pursuit
    case 1577: return -1.f;
    case 1579: return -.40f;
    case 1583: return .15f;
    case 1674: return .85f; // pride in her squad
    case 1689: return -.25f;

    // The mask, the chase and the arrest.
    case 2113: case 2599: case 2850: case 3138:
        return -.65f;
    case 2115: case 2140: case 2142: case 2143: case 2580: case 2852:
        return -1.f;
    case 2139: case 2144: case 2146: case 2147: case 2148: case 2149:
        return -.80f;
    case 2552: case 3113: return -.30f;
    case 2584: return -.55f;
    case 2856: return 1.f;
    case 2857: return .55f;
    case 2859: return .35f;

    // Confrontation, rescue and the closing conversation.
    case 4485: case 4491: case 4502: case 4628: return -.30f;
    case 4487: case 4489: case 4501: case 4506: return -.65f;
    case 4626: return -.85f;
    case 4631: return -1.f;
    case 4641: return .70f;
    case 4643: return .85f;

    // Short successes and frustration. A cough, pain or alarm stays neutral.
    case 4879: case 4883: case 4885: return .80f;
    case 4880: case 4881: return 1.f;
    case 4887: case 4889: case 4890: case 4896: case 4897: case 4898:
        return -.30f;
    case 4888: case 4891: return -.55f;
    default: return 0.f;
    }
}
} // namespace studio_acting
