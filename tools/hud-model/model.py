"""경량 U-Net. int8 양자화 친화적 연산만 사용:
Conv3x3 + BatchNorm + ReLU, MaxPool, Nearest Upsample + Conv. (전치합성곱/어텐션 없음)
입력 3x144x256 -> 출력 1x144x256 로짓.
"""
import torch
import torch.nn as nn


def block(cin, cout):
    return nn.Sequential(
        nn.Conv2d(cin, cout, 3, padding=1, bias=False),
        nn.BatchNorm2d(cout),
        nn.ReLU(inplace=True),
        nn.Conv2d(cout, cout, 3, padding=1, bias=False),
        nn.BatchNorm2d(cout),
        nn.ReLU(inplace=True),
    )


class HudNet(nn.Module):
    def __init__(self, base=16):
        super().__init__()
        b = base
        self.e1 = block(3, b)          # 144x256
        self.e2 = block(b, b * 2)      # 72x128
        self.e3 = block(b * 2, b * 4)  # 36x64
        self.mid = block(b * 4, b * 8)  # 18x32
        self.pool = nn.MaxPool2d(2)
        self.up = nn.Upsample(scale_factor=2, mode="nearest")
        self.d3 = block(b * 8 + b * 4, b * 4)
        self.d2 = block(b * 4 + b * 2, b * 2)
        self.d1 = block(b * 2 + b, b)
        self.head = nn.Conv2d(b, 1, 1)

    def forward(self, x):
        e1 = self.e1(x)
        e2 = self.e2(self.pool(e1))
        e3 = self.e3(self.pool(e2))
        m = self.mid(self.pool(e3))
        d3 = self.d3(torch.cat([self.up(m), e3], 1))
        d2 = self.d2(torch.cat([self.up(d3), e2], 1))
        d1 = self.d1(torch.cat([self.up(d2), e1], 1))
        return self.head(d1)


if __name__ == "__main__":
    net = HudNet()
    n = sum(p.numel() for p in net.parameters())
    print(f"params {n:,}")
    print(net(torch.zeros(2, 3, 144, 256)).shape)
