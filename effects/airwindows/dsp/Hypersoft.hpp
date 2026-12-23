// Hypersoft, by Chris Johnson (Airwindows), MIT licence. Made by generate/make.mjs from
// src/autogen_airwin/Hypersoft{.h,.cpp,Proc.cpp}; its changes are listed there.
#pragma once
#include "../algorithm.hpp"

namespace airwindows::Hypersoft {
enum {
	kParamA =0,
	kParamB =1,
	kParamC =2,
	kParamD =3,
  kNumParameters = 4
};

struct Hypersoft final : Algorithm {
Hypersoft(double rate, uint32_t seed) : Algorithm(rate, seed) {
	A = 0.5;
	B = 0.5;
	C = 0.5;
	D = 0.5;

	lastSampleL = 0.0;
	lastSampleR = 0.0;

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

	double inputGain = A*2.0;
	if (inputGain > 1.0) inputGain *= inputGain; else inputGain = 1.0-pow(1.0-inputGain,2);
	//this is the fader curve from ConsoleX with 0.5 being unity gain
	int stages = (int)(B*12.0)+2;
	//each stage brings in an additional layer of harmonics on the waveshaping
	double bright = (1.0-C)*0.15;
	//higher slews suppress these higher harmonics when they are sure to just alias
	double outputGain = D*2.0;
	if (outputGain > 1.0) outputGain *= outputGain; else outputGain = 1.0-pow(1.0-outputGain,2);
	outputGain *= 0.68;
	//this is the fader curve from ConsoleX, rescaled to work with Hypersoft

    while (--sampleFrames >= 0)
    {
		double inputSampleL = *in1;
		double inputSampleR = *in2;
		if (fabs(inputSampleL)<1.18e-23) inputSampleL = fpdL * 1.18e-17;
		if (fabs(inputSampleR)<1.18e-23) inputSampleR = fpdR * 1.18e-17;

		inputSampleL *= inputGain;
		inputSampleR *= inputGain;

		inputSampleL = sin(inputSampleL); inputSampleL += (sin(inputSampleL*2.0)/2.0);
		inputSampleR = sin(inputSampleR); inputSampleR += (sin(inputSampleR*2.0)/2.0);
		for (int count = 2; count<stages; count++){
			inputSampleL += ((sin(inputSampleL*(double)count)/(double)pow(count,3))*fmax(0.0,1.0-fabs((inputSampleL-lastSampleL)*bright*(double)(count*count))));
			inputSampleR += ((sin(inputSampleR*(double)count)/(double)pow(count,3))*fmax(0.0,1.0-fabs((inputSampleR-lastSampleR)*bright*(double)(count*count))));
		}
		lastSampleL = inputSampleL;
		lastSampleR = inputSampleR;

		inputSampleL *= outputGain;
		inputSampleR *= outputGain;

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

	double lastSampleL;
	double lastSampleR;

	uint32_t fpdL;
	uint32_t fpdR;
	//default stuff
};
}  // namespace
