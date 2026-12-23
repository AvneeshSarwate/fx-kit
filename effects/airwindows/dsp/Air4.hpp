// Air4, by Chris Johnson (Airwindows), MIT licence. Made by generate/make.mjs from
// src/autogen_airwin/Air4{.h,.cpp,Proc.cpp}; its changes are listed there.
#pragma once
#include "../algorithm.hpp"

namespace airwindows::Air4 {
enum {
	kParamA =0,
	kParamB =1,
	kParamC =2,
	kParamD =3,
  kNumParameters = 4
};

struct Air4 final : Algorithm {
Air4(double rate, uint32_t seed) : Algorithm(rate, seed) {
	A = 0.5;
	B = 0.5;
	C = 0.52;
	D = 0.0;

	for (int x = 0; x < air_total; x++) air[x] = 0.0;

	fpdL = 1.0; while (fpdL < 16386) fpdL = random()*UINT32_MAX;
	fpdR = 1.0; while (fpdR < 16386) fpdR = random()*UINT32_MAX;
	//this is reset: values being initialized only once. Startup values, whatever they are.

}

void setParameter(VstInt32 index, float value) override {
    switch (index) {
        case kParamA: A = value; break;
        case kParamB: B = value; break;
        case kParamC: C = value; break;
        case kParamD: D = value; break;
        default: break; // unknown parameter, shouldn't happen!
    }
}

void processReplacing(float **inputs, float **outputs, VstInt32 sampleFrames) override {
    float* in1  =  inputs[0];
    float* in2  =  inputs[1];
    float* out1 = outputs[0];
    float* out2 = outputs[1];

	double overallscale = 1.0;
	overallscale /= 44100.0;
	overallscale *= getSampleRate();

	double airGain = A*2.0;
	if (airGain > 1.0) airGain = pow(airGain,3.0+sqrt(overallscale));
	double gndGain = B*2.0;
	double threshSinew = pow(C,2)/overallscale;
	double depthSinew = D;

    while (--sampleFrames >= 0)
    {
		double inputSampleL = *in1;
		double inputSampleR = *in2;
		if (fabs(inputSampleL)<1.18e-23) inputSampleL = fpdL * 1.18e-17;
		if (fabs(inputSampleR)<1.18e-23) inputSampleR = fpdR * 1.18e-17;
		double drySampleL = inputSampleL;
		double drySampleR = inputSampleR;

		air[pvSL4] = air[pvAL4] - air[pvAL3];
		air[pvSL3] = air[pvAL3] - air[pvAL2];
		air[pvSL2] = air[pvAL2] - air[pvAL1];
		air[pvSL1] = air[pvAL1] - inputSampleL;

		air[accSL3] = air[pvSL4] - air[pvSL3];
		air[accSL2] = air[pvSL3] - air[pvSL2];
		air[accSL1] = air[pvSL2] - air[pvSL1];

		air[acc2SL2] = air[accSL3] - air[accSL2];
		air[acc2SL1] = air[accSL2] - air[accSL1];

		air[outAL] = -(air[pvAL1] + air[pvSL3] + air[acc2SL2] - ((air[acc2SL2] + air[acc2SL1])*0.5));

		air[gainAL] *= 0.5;
		air[gainAL] += fabs(drySampleL-air[outAL])*0.5;
		if (air[gainAL] > 0.3*sqrt(overallscale)) air[gainAL] = 0.3*sqrt(overallscale);
		air[pvAL4] = air[pvAL3];
		air[pvAL3] = air[pvAL2];
		air[pvAL2] = air[pvAL1];
		air[pvAL1] = (air[gainAL] * air[outAL]) + drySampleL;

		double gnd = drySampleL - ((air[outAL]*0.5)+(drySampleL*(0.457-(0.017*overallscale))));
		double temp = (gnd + air[gndavgL])*0.5; air[gndavgL] = gnd; gnd = temp;
		inputSampleL = ((drySampleL-gnd)*airGain)+(gnd*gndGain);

		air[pvSR4] = air[pvAR4] - air[pvAR3];
		air[pvSR3] = air[pvAR3] - air[pvAR2];
		air[pvSR2] = air[pvAR2] - air[pvAR1];
		air[pvSR1] = air[pvAR1] - inputSampleR;

		air[accSR3] = air[pvSR4] - air[pvSR3];
		air[accSR2] = air[pvSR3] - air[pvSR2];
		air[accSR1] = air[pvSR2] - air[pvSR1];

		air[acc2SR2] = air[accSR3] - air[accSR2];
		air[acc2SR1] = air[accSR2] - air[accSR1];

		air[outAR] = -(air[pvAR1] + air[pvSR3] + air[acc2SR2] - ((air[acc2SR2] + air[acc2SR1])*0.5));

		air[gainAR] *= 0.5;
		air[gainAR] += fabs(drySampleR-air[outAR])*0.5;
		if (air[gainAR] > 0.3*sqrt(overallscale)) air[gainAR] = 0.3*sqrt(overallscale);
		air[pvAR4] = air[pvAR3];
		air[pvAR3] = air[pvAR2];
		air[pvAR2] = air[pvAR1];
		air[pvAR1] = (air[gainAR] * air[outAR]) + drySampleR;

		gnd = drySampleR - ((air[outAR]*0.5)+(drySampleR*(0.457-(0.017*overallscale))));
		temp = (gnd + air[gndavgR])*0.5; air[gndavgR] = gnd; gnd = temp;
		inputSampleR = ((drySampleR-gnd)*airGain)+(gnd*gndGain);

		temp = inputSampleL; if (temp > 1.0) temp = 1.0; if (temp < -1.0) temp = -1.0;
		double sinew = threshSinew * cos(air[lastSL]*air[lastSL]);
		if (temp - air[lastSL] > sinew) temp = air[lastSL] + sinew;
		if (-(temp - air[lastSL]) > sinew) temp = air[lastSL] - sinew;
		air[lastSL] = temp;
		if (air[lastSL] > 1.0) air[lastSL] = 1.0;
		if (air[lastSL] < -1.0) air[lastSL] = -1.0;
		inputSampleL = (inputSampleL * (1.0-depthSinew))+(air[lastSL]*depthSinew);
		temp = inputSampleR; if (temp > 1.0) temp = 1.0; if (temp < -1.0) temp = -1.0;
		sinew = threshSinew * cos(air[lastSR]*air[lastSR]);
		if (temp - air[lastSR] > sinew) temp = air[lastSR] + sinew;
		if (-(temp - air[lastSR]) > sinew) temp = air[lastSR] - sinew;
		air[lastSR] = temp;
		if (air[lastSR] > 1.0) air[lastSR] = 1.0;
		if (air[lastSR] < -1.0) air[lastSR] = -1.0;
		inputSampleR = (inputSampleR * (1.0-depthSinew))+(air[lastSR]*depthSinew);
		//run Sinew to stop excess slews, but run a dry/wet to allow a range of brights

		//begin 32 bit stereo floating point dither
		int expon; expon = exponentOf((float)inputSampleL);
		fpdL ^= fpdL << 13; fpdL ^= fpdL >> 17; fpdL ^= fpdL << 5;
		inputSampleL += ((double(fpdL)-uint32_t(0x7fffffff)) * 5.5e-36 * powerOfTwo(expon+62));
		expon = exponentOf((float)inputSampleR);
		fpdR ^= fpdR << 13; fpdR ^= fpdR >> 17; fpdR ^= fpdR << 5;
		inputSampleR += ((double(fpdR)-uint32_t(0x7fffffff)) * 5.5e-36 * powerOfTwo(expon+62));
		//end 32 bit stereo floating point dither

		*out1 = inputSampleL;
		*out2 = inputSampleR;

		in1++;
		in2++;
		out1++;
		out2++;
    }
}

private:

    float A;
    float B;
    float C;
    float D;

	enum {
		pvAL1,
		pvSL1,
		accSL1,
		acc2SL1,
		pvAL2,
		pvSL2,
		accSL2,
		acc2SL2,
		pvAL3,
		pvSL3,
		accSL3,
		pvAL4,
		pvSL4,
		gndavgL,
		outAL,
		gainAL,
		lastSL,
		pvAR1,
		pvSR1,
		accSR1,
		acc2SR1,
		pvAR2,
		pvSR2,
		accSR2,
		acc2SR2,
		pvAR3,
		pvSR3,
		accSR3,
		pvAR4,
		pvSR4,
		gndavgR,
		outAR,
		gainAR,
		lastSR,
		air_total
	};
	double air[air_total];

	uint32_t fpdL;
	uint32_t fpdR;
	//default stuff
};
}  // namespace
