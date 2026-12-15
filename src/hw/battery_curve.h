#pragma once
// Typical single-cell Li-ion open-circuit voltage -> percent. A generic curve,
// NOT calibrated to this device's cell; loaded voltage reads lower than rest.
inline int battMvToPct(int mV) {
  static const short T[][2] = {   // {mV, pct}, descending
    {4200,100},{4150,95},{4110,90},{4080,85},{4020,80},{3980,75},{3950,70},
    {3910,65},{3870,60},{3850,55},{3840,50},{3820,45},{3800,40},{3790,35},
    {3770,30},{3750,25},{3730,20},{3710,15},{3690,10},{3610,5},{3270,0}};
  const int n = sizeof(T) / sizeof(T[0]);
  if (mV >= T[0][0])   return 100;
  if (mV <= T[n-1][0]) return 0;
  for (int i = 1; i < n; i++)
    if (mV >= T[i][0])
      return T[i][1] + (T[i-1][1] - T[i][1]) * (mV - T[i][0]) / (T[i-1][0] - T[i][0]);
  return 0;
}
