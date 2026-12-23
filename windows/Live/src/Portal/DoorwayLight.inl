// This pass measures the light the player actually saw, after Skyrim's
// tonemapping. Never blend the old frame into the new one. Only a coarse
// local color transform is applied to the current, moving image.
namespace
{
	using Microsoft::WRL::ComPtr;

	struct DoorLight
	{
		ComPtr<ID3D11PixelShader> measure, apply;
		ComPtr<ID3D11Buffer> parameters;
		ComPtr<ID3D11Texture2D> field, current;
		ComPtr<ID3D11RenderTargetView> fieldTarget;
		ComPtr<ID3D11ShaderResourceView> fieldView, currentView;
		bool failed = false;
	} lightTransfer;

	bool PrepareLightTransfer(ID3D11Device* device)
	{
		auto& fx = lightTransfer;
		if (fx.failed) return false;
		if (fx.apply) return true;
		if (!EnsurePipeline(device)) return false;
		static const char shader[] = R"(
			Texture2D<float4> Current : register(t0);
			Texture2D<float4> Other : register(t1);
			SamplerState Linear : register(s0);
			cbuffer Crossing : register(b0) { float2 pixel; float weight; float spread; };
			static const float2 size = float2(64, 36);
			static const float3 Y = float3(.2126, .7152, .0722);
			float4 Stats(float3 c) {
				float y = dot(c,Y);
				return float4(c,y*y);
			}
			float4 Measure(float4 pos : SV_Position) : SV_Target {
				float4 oldLight = 0, newLight = 0;
				// Sample overlapping neighborhoods. Widen the comparison
				// as we move away from the common point at the threshold.
				// A denser grid with fewer taps per point keeps the total
				// sample count below the original 40 x 24 pass.
				[loop] for(int y=0; y<6; ++y) {
					[loop] for(int x=0; x<6; ++x) {
						float2 uv = (pos.xy + (float2(x,y)-2.5) * (spread*.225)) / size;
						oldLight += Stats(Other.SampleLevel(Linear,uv,0).rgb);
						newLight += Stats(Current.SampleLevel(Linear,uv,0).rgb);
					}
				}
				oldLight /= 36.0;
				newLight /= 36.0;
				float a = dot(oldLight.rgb,Y), b = dot(newLight.rgb,Y);
				float varianceA = max(0,oldLight.w-a*a);
				float varianceB = max(0,newLight.w-b*b);
				float contrast = clamp(sqrt((varianceA+.002)/(varianceB+.002)),.68,1.50);
				float3 shift = clamp(oldLight.rgb-newLight.rgb, -.24,.24);
				return float4(shift + newLight.rgb*(1-contrast),contrast);
			}
			float4 Apply(float4 pos : SV_Position) : SV_Target {
				float4 live = Current.Load(int3(pos.xy,0));
				float4 field = Other.SampleLevel(Linear,pos.xy*pixel,0);
				float3 adjusted = live.rgb*field.a + field.rgb;
				// Keep dark edges and bright details intact.
				float y = dot(live.rgb,Y);
				float mask = smoothstep(.005,.07,y) * (1-smoothstep(.78,.99,y));
				float3 change = clamp(adjusted-live.rgb,-.24,.24);
				return float4(saturate(live.rgb + change*weight*mask), live.a);
			}
		)";
		auto make = [&](const char* entry, ComPtr<ID3D11PixelShader>& target) {
			ComPtr<ID3DBlob> code, error;
			if (FAILED(::D3DCompile(shader, sizeof(shader)-1, "DoorwayLight", nullptr, nullptr, entry,
					"ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &error))) {
				logger::warn("door light: {} failed: {}", entry, error ? static_cast<char*>(error->GetBufferPointer()) : "no diagnostics");
				return false;
			}
			return SUCCEEDED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &target));
		};
		D3D11_BUFFER_DESC cb{ 16, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
		D3D11_TEXTURE2D_DESC grid{ 64, 36, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, { 1,0 }, D3D11_USAGE_DEFAULT,
			D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, 0 };
		fx.failed = !make("Measure",fx.measure) || !make("Apply",fx.apply) ||
		    FAILED(device->CreateBuffer(&cb,nullptr,&fx.parameters)) ||
		    FAILED(device->CreateTexture2D(&grid,nullptr,&fx.field)) ||
		    FAILED(device->CreateShaderResourceView(fx.field.Get(),nullptr,&fx.fieldView)) ||
		    FAILED(device->CreateRenderTargetView(fx.field.Get(),nullptr,&fx.fieldTarget));
		if (fx.failed) logger::warn("door light: local light interpolation unavailable");
		return !fx.failed;
	}
}

namespace Portal::Snapshot
{
	bool InterpolateLight(void* a_back, void* a_previous, float a_weight, float a_spread)
	{
		auto* back = static_cast<ID3D11Texture2D*>(a_back);
		auto* previous = static_cast<ID3D11Texture2D*>(a_previous);
		auto* device = Device();
		auto* ctx = Context();
		if (!device || !ctx || !back || !previous || !PrepareLightTransfer(device)) return false;
		D3D11_TEXTURE2D_DESC d{}, last{};
		back->GetDesc(&d);
		previous->GetDesc(&last);
		if (d.Width != last.Width || d.Height != last.Height || d.Format != last.Format ||
		    d.SampleDesc.Count != 1 || d.ArraySize != 1 || d.MipLevels != 1 ||
		    (d.Format != DXGI_FORMAT_R8G8B8A8_UNORM && d.Format != DXGI_FORMAT_B8G8R8A8_UNORM &&
		     d.Format != DXGI_FORMAT_R10G10B10A2_UNORM)) return false;
		auto& fx = lightTransfer;
		D3D11_TEXTURE2D_DESC have{};
		if (fx.current) fx.current->GetDesc(&have);
		if (have.Width != d.Width || have.Height != d.Height || have.Format != d.Format || !fx.currentView) {
			fx.currentView.Reset();
			fx.current.Reset();
			d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			d.MiscFlags = d.CPUAccessFlags = 0;
			d.Usage = D3D11_USAGE_DEFAULT;
			if (FAILED(device->CreateTexture2D(&d,nullptr,&fx.current)) ||
			    FAILED(device->CreateShaderResourceView(fx.current.Get(),nullptr,&fx.currentView))) return false;
		}
		ComPtr<ID3D11ShaderResourceView> from;
		ComPtr<ID3D11RenderTargetView> output;
		if (FAILED(device->CreateShaderResourceView(previous,nullptr,&from)) ||
		    FAILED(device->CreateRenderTargetView(back,nullptr,&output))) return false;
		const float parameters[]{1.f/d.Width,1.f/d.Height,a_weight,a_spread};
		Upload(ctx,fx.parameters.Get(),parameters,sizeof(parameters));
		SavedState saved(ctx);
		ctx->OMSetRenderTargets(0,nullptr,nullptr);
		ctx->CopyResource(fx.current.Get(), back);
		ctx->OMSetDepthStencilState(pipeline.noDepth,0);
		ctx->OMSetBlendState(pipeline.opaque,nullptr,0xFFFFFFFF);
		ctx->RSSetState(pipeline.raster);
		ctx->VSSetShader(pipeline.captureVS,nullptr,0);
		ctx->GSSetShader(nullptr,nullptr,0);
		ctx->HSSetShader(nullptr,nullptr,0);
		ctx->DSSetShader(nullptr,nullptr,0);
		ctx->IASetInputLayout(nullptr);
		ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		ctx->PSSetSamplers(0,1,&pipeline.sampler);
		ctx->PSSetConstantBuffers(0,1,fx.parameters.GetAddressOf());
		auto draw = [&](float w, float h, ID3D11RenderTargetView* dest, ID3D11PixelShader* shader, ID3D11ShaderResourceView* aux) {
			const D3D11_VIEWPORT viewport{0,0,w,h,0,1};
			ctx->RSSetViewports(1,&viewport);
			ctx->OMSetRenderTargets(1,&dest,nullptr);
			ID3D11ShaderResourceView* views[]{fx.currentView.Get(),aux};
			ctx->PSSetShaderResources(0,2,views);
			ctx->PSSetShader(shader,nullptr,0);
			ctx->Draw(3,0);
		};
		draw(64.f,36.f,fx.fieldTarget.Get(),fx.measure.Get(),from.Get());
		draw(static_cast<float>(d.Width),static_cast<float>(d.Height),output.Get(),fx.apply.Get(),fx.fieldView.Get());
		return true;
	}
}

