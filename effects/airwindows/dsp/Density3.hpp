// Density3, by Chris Johnson (Airwindows), MIT licence. Made by generate/make.mjs from
// src/autogen_airwin/Density3{.h,.cpp,Proc.cpp}; its changes are listed there.
#pragma once
#include "../algorithm.hpp"

namespace airwindows::Density3 {
enum {
	kParamA =0,
	kParamB =1,
	kParamC =2,
	kParamD =3,
  kNumParameters = 4
};

struct Density3 final : Algorithm {
Density3(double rate, uint32_t seed) : Algorithm(rate, seed) {
	A = 0.0;
	B = 0.0;
	C = 1.0;
	D = 1.0;

	iirSampleL = 0.0;
	iirSampleR = 0.0;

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
	double density = A*5.0;
	double iirAmount = pow(B,3)/overallscale;
	if (iirAmount == 0.0) {iirSampleL = 0.0; iirSampleR = 0.0;}
	double output = C;
	double wet = D;

    while (--sampleFrames >= 0)
    {
		double inputSampleL = *in1;
		double inputSampleR = *in2;
		if (fabs(inputSampleL)<1.18e-23) inputSampleL = fpdL * 1.18e-17;
		if (fabs(inputSampleR)<1.18e-23) inputSampleR = fpdR * 1.18e-17;
		double drySampleL = inputSampleL;
		double drySampleR = inputSampleR;

		iirSampleL = (iirSampleL * (1.0 - iirAmount)) + (inputSampleL * iirAmount);
		inputSampleL -= iirSampleL;
		iirSampleR = (iirSampleR * (1.0 - iirAmount)) + (inputSampleR * iirAmount);
		inputSampleR -= iirSampleR;

		double altered = inputSampleL;
		if (density > 1.0) {
			altered = fmax(fmin(inputSampleL*density*M_PI_2,M_PI_2),-M_PI_2);
			double X = altered*altered;
			double temp = altered*X;
			altered -= (temp / 6.0); temp *= X;
			altered += (temp / 120.0); temp *= X;
			altered -= (temp / 5040.0); temp *= X;
			altered += (temp / 362880.0); temp *= X;
			altered -= (temp / 39916800.0);
		}
		if (density < 1.0) {
			altered = fmax(fmin(inputSampleL,1.0),-1.0);
			double polarity = altered;
			double X = inputSampleL * altered;
			double temp = X;
			altered = (temp / 2.0); temp *= X;
			altered -= (temp / 24.0); temp *= X;
			altered += (temp / 720.0); temp *= X;
			altered -= (temp / 40320.0); temp *= X;
			altered += (temp / 3628800.0);
			altered *= ((polarity<0.0)?-1.0:1.0);
		}
		if (density > 2.0) inputSampleL = altered;
		else inputSampleL = (inputSampleL*(1.0-fabs(density-1.0)))+(altered*fabs(density-1.0));

		altered = inputSampleR;
		if (density > 1.0) {
			altered = fmax(fmin(inputSampleR*density*M_PI_2,M_PI_2),-M_PI_2);
			double X = altered*altered;
			double temp = altered*X;
			altered -= (temp / 6.0); temp *= X;
			altered += (temp / 120.0); temp *= X;
			altered -= (temp / 5040.0); temp *= X;
			altered += (temp / 362880.0); temp *= X;
			altered -= (temp / 39916800.0);
		}
		if (density < 1.0) {
			altered = fmax(fmin(inputSampleR,1.0),-1.0);
			double polarity = altered;
			double X = inputSampleR * altered;
			double temp = X;
			altered = (temp / 2.0); temp *= X;
			altered -= (temp / 24.0); temp *= X;
			altered += (temp / 720.0); temp *= X;
			altered -= (temp / 40320.0); temp *= X;
			altered += (temp / 3628800.0);
			altered *= ((polarity<0.0)?-1.0:1.0);
		}
		if (density > 2.0) inputSampleR = altered;
		else inputSampleR = (inputSampleR*(1.0-fabs(density-1.0)))+(altered*fabs(density-1.0));

		inputSampleL = (drySampleL*(1.0-wet))+(inputSampleL*output*wet);
		inputSampleR = (drySampleR*(1.0-wet))+(inputSampleR*output*wet);

		//begin 32 bit stereo floating point dither
		int expon; expon = exponentOf((float)inputSampleL);
		fpdL ^= fpdL << 13; fpdL ^= fpdL >> 17; fpdL ^= fpdL << 5;
		inputSampleL += ((double(fpdL)-uint32_t(0x7fffffff)) * 3.553e-44 * powerOfTwo(expon+62));
		expon = exponentOf((float)inputSampleR);
		fpdR ^= fpdR << 13; fpdR ^= fpdR >> 17; fpdR ^= fpdR << 5;
		if (fpdL-fpdR < 1073741824 || fpdR-fpdL < 1073741824) {
			fpdR ^= fpdR << 13; fpdR ^= fpdR >> 17; fpdR ^= fpdR << 5;}
		inputSampleR += ((double(fpdR)-uint32_t(0x7fffffff)) * 3.553e-44 * powerOfTwo(expon+62));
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

	double iirSampleL;
	double iirSampleR;

	uint32_t fpdL;
	uint32_t fpdR;
	//default stuff
};
}  // namespace
